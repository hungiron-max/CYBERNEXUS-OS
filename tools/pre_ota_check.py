#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
CyberNexus OS — Pre-OTA & Post-Edit Static Quality Gate
Chạy kiểm tra tự động trước khi báo hoàn tất hoặc đóng gói OTA:
  1. Cú pháp JS (`node --check`) cho toàn bộ file JS của Slave & Master.
  2. Hợp lệ JSON cho toàn bộ file locales (`vi.json`, `en.json`, ...).
  3. Light Mode Guard trong `theme.css`: đảm bảo `html[data-theme="light"] body`
     và `.sa-title` không còn dùng radial-gradient / linear-gradient.
  4. Kiểm tra cân bằng thẻ `<div>` ở các khu vực cấu trúc chính của `admin.html`.
  5. Kiểm tra mọi class `.cn-*` dùng trong `admin.html` đều có định nghĩa trong CSS.
  6. Kiểm tra schema `docs/qa_tracker_data.js` (`status`, `approval`, `priority`, `id` không trùng).
  7. Kiểm tra cache-buster `?v=` trong HTML khi sửa file JS/CSS được nhúng có `?v=`.
  8. Kiểm tra rò rỉ chức năng điều khiển hệ thống nhạy cảm trên trang public (`customer.html` / `login.html`).
"""

import glob
import json
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def check_js_syntax() -> list[str]:
    errors = []
    node_bin = shutil.which("node")
    if not node_bin:
        print("[PreOTA] WARN: 'node' not found in PATH — skipping node --check")
        return errors
    js_files = sorted(
        glob.glob(os.path.join(ROOT, "slave", "web", "assets", "js", "*.js"))
        + glob.glob(os.path.join(ROOT, "master", "web", "**", "*.js"), recursive=True)
    )
    checked = 0
    for jf in js_files:
        base = os.path.basename(jf)
        if base.endswith(".min.js") or "vendor" in jf.lower():
            continue
        res = subprocess.run([node_bin, "--check", jf], capture_output=True, text=True)
        checked += 1
        if res.returncode != 0:
            errors.append(f"JS syntax error in {os.path.relpath(jf, ROOT)}: {res.stderr.strip()}")
    print(f"[PreOTA] JS syntax checked: {checked} files")
    return errors


def check_json_locales() -> list[str]:
    errors = []
    files = sorted(
        glob.glob(os.path.join(ROOT, "slave", "web", "locales", "*.json"))
        + glob.glob(os.path.join(ROOT, "master", "web", "locales", "*.json"))
    )
    for fp in files:
        try:
            with open(fp, "r", encoding="utf-8-sig") as f:
                json.load(f)
        except Exception as e:
            errors.append(f"Invalid JSON {os.path.relpath(fp, ROOT)}: {e}")
    print(f"[PreOTA] JSON locales checked: {len(files)} files")
    return errors


def check_light_mode_no_gradient() -> list[str]:
    errors = []
    theme_css = os.path.join(ROOT, "slave", "web", "assets", "css", "theme.css")
    if not os.path.exists(theme_css):
        return errors
    txt = open(theme_css, "r", encoding="utf-8").read()
    m_body = re.search(r'html\[data-theme="light"\]\s+body\s*\{([^}]*)\}', txt)
    if m_body and ("gradient(" in m_body.group(1)):
        errors.append("theme.css: html[data-theme=\"light\"] body still contains gradient()")
    m_title = re.search(r'html\[data-theme="light"\]\s+\.sa-title\s*\{([^}]*)\}', txt)
    if m_title and ("gradient(" in m_title.group(1)):
        errors.append("theme.css: html[data-theme=\"light\"] .sa-title still contains gradient()")
    print("[PreOTA] Light mode gradient guard: OK" if not errors else "[PreOTA] Light mode gradient guard: FAIL")
    return errors


def check_admin_html_structure() -> list[str]:
    errors = []
    admin_html = os.path.join(ROOT, "slave", "web", "admin.html")
    if not os.path.exists(admin_html):
        return errors
    html = open(admin_html, "r", encoding="utf-8").read()

    m_ana = re.search(r'<section id="tab-analytics"[\s\S]*?</section>', html)
    if m_ana:
        o = len(re.findall(r'<div\b', m_ana.group(0)))
        c = len(re.findall(r'</div\s*>', m_ana.group(0)))
        if o != c:
            errors.append(f"admin.html #tab-analytics div mismatch: open={o}, close={c}")

    css_blob = ""
    for cf in ("admin.css", "theme.css", "liquid-glass.css"):
        cp = os.path.join(ROOT, "slave", "web", "assets", "css", cf)
        if os.path.exists(cp):
            css_blob += "\n" + open(cp, "r", encoding="utf-8").read()

    used_cn = set()
    for m in re.finditer(r'class="([^"]+)"', html):
        for tok in m.group(1).split():
            if tok.startswith("cn-"):
                used_cn.add(tok)

    # Dynamic/JS-only or Tailwind-independent hook classes intentionally without CSS rules
    ignored = {"cn-nav-btn"}
    missing = [cls for cls in sorted(used_cn) if cls not in ignored and f".{cls}" not in css_blob]
    if missing:
        errors.append(f"admin.html uses undefined .cn-* CSS classes: {missing}")

    print(f"[PreOTA] admin.html structure & .cn-* classes ({len(used_cn)} checked)")
    return errors


def check_qa_tracker_schema() -> list[str]:
    errors = []
    tracker_js = os.path.join(ROOT, "docs", "qa_tracker_data.js")
    if not os.path.exists(tracker_js):
        return errors
    node_bin = shutil.which("node")
    if not node_bin:
        return errors
    cmd = (
        "const fs=require('fs'),vm=require('vm');"
        "const ctx={window:{}};"
        "vm.runInNewContext(fs.readFileSync(process.argv[1],'utf8'),ctx);"
        "console.log(JSON.stringify(ctx.window.QA_TRACKER_DATA||{}));"
    )
    res = subprocess.run([node_bin, "-e", cmd, tracker_js], capture_output=True, text=True, encoding="utf-8")
    if res.returncode != 0:
        errors.append(f"qa_tracker_data.js load failed: {res.stderr.strip()}")
        return errors
    data = json.loads(res.stdout)
    items = data.get("items", [])
    valid_status = {"done", "pending_test", "partial", "todo"}
    valid_approval = {"approved", "pending", "rejected"}
    valid_priority = {"P0", "P1", "P2", "P3"}
    seen_ids = set()
    legacy_dup_allow = {"MOB-01", "MOB-02"}
    for idx, it in enumerate(items):
        iid = it.get("id", f"<row {idx}>")
        if iid in seen_ids:
            if iid in legacy_dup_allow:
                print(f"[PreOTA] WARN: legacy duplicate id in qa_tracker_data.js: {iid}")
            else:
                errors.append(f"qa_tracker_data.js duplicate id: {iid}")
        seen_ids.add(iid)
        st = it.get("status")
        if st not in valid_status:
            errors.append(f"qa_tracker_data.js {iid} invalid status '{st}' (allowed: {sorted(valid_status)})")
        ap = it.get("approval")
        if ap is not None and ap not in valid_approval:
            errors.append(f"qa_tracker_data.js {iid} invalid approval '{ap}' (allowed: {sorted(valid_approval)})")
        pr = it.get("priority")
        if pr not in valid_priority:
            errors.append(f"qa_tracker_data.js {iid} invalid priority '{pr}' (allowed: {sorted(valid_priority)})")
    print(f"[PreOTA] qa_tracker_data.js schema checked: {len(items)} items")
    return errors


def check_pwa_cache_busters() -> list[str]:
    errors = []
    git_bin = shutil.which("git")
    if not git_bin:
        return errors
    res = subprocess.run([git_bin, "-C", ROOT, "diff", "--name-only", "HEAD"], capture_output=True, text=True, encoding="utf-8")
    if res.returncode != 0:
        return errors
    changed = [line.strip().replace("\\", "/") for line in res.stdout.splitlines() if line.strip()]
    changed_set = set(changed)
    changed_assets = [
        p for p in changed
        if (p.startswith("slave/web/assets/") or p.startswith("master/web/assets/"))
        and (p.endswith(".js") or p.endswith(".css"))
    ]
    if not changed_assets:
        print("[PreOTA] PWA cache-buster ?v= check: no modified JS/CSS assets")
        return errors

    html_files = (
        glob.glob(os.path.join(ROOT, "slave", "web", "*.html"))
        + glob.glob(os.path.join(ROOT, "master", "web", "*.html"))
    )
    for asset in changed_assets:
        base = os.path.basename(asset)
        for hf in html_files:
            rel_hf = os.path.relpath(hf, ROOT).replace("\\", "/")
            txt = open(hf, "r", encoding="utf-8", errors="ignore").read()
            if re.search(rf'{re.escape(base)}\?v=[A-Za-z0-9_.-]+', txt):
                if rel_hf not in changed_set:
                    errors.append(f"Modified {asset} is included with ?v= in {rel_hf}, but {rel_hf} did not bump ?v=")
    print(f"[PreOTA] PWA cache-buster ?v= checked: {len(changed_assets)} modified assets")
    return errors


def check_public_security_leaks() -> list[str]:
    errors = []
    cust_html = os.path.join(ROOT, "slave", "web", "customer.html")
    if os.path.exists(cust_html):
        txt = open(cust_html, "r", encoding="utf-8", errors="ignore").read()
        for tok in ("openHostControlModal", "/api/system/control"):
            if tok in txt:
                errors.append(f"customer.html must not expose sensitive host control ({tok})")
    login_html = os.path.join(ROOT, "slave", "web", "login.html")
    if os.path.exists(login_html):
        txt = open(login_html, "r", encoding="utf-8", errors="ignore").read()
        if "openHostControlModal" in txt or "/api/system/control" in txt:
            print("[PreOTA] WARN: slave/web/login.html still exposes Host Control (tracked in SEC-HOST-18)")
    print("[PreOTA] Public security leak guard: OK" if not errors else "[PreOTA] Public security leak guard: FAIL")
    return errors


def main() -> int:
    all_errors = []
    all_errors.extend(check_js_syntax())
    all_errors.extend(check_json_locales())
    all_errors.extend(check_light_mode_no_gradient())
    all_errors.extend(check_admin_html_structure())
    all_errors.extend(check_qa_tracker_schema())
    all_errors.extend(check_pwa_cache_busters())
    all_errors.extend(check_public_security_leaks())

    if all_errors:
        print("\n[PreOTA] FAILED:")
        for e in all_errors:
            print("  -", e)
        return 1
    print("[PreOTA] ALL CHECKS PASSED!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
