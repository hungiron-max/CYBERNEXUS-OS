#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
CYBERNEXUS OS — ZERO-POWERSHELL / ZERO-CMD BUILD, PUBLISH, SIGN & ROLLBACK TOOL
================================================================================
- Single Source of Truth (Source & Runtime): X:\\My Drive\\Code dev\\cybernexus-os
- Out-of-source C++ Windows Build Dir:       H:\\CyberNexus_Build\\cybernexus-os
- Release Binary Snapshot Archive:           H:\\CyberNexus_Releases\\v<app>_<ota>
- All subprocess calls strictly use shell=False (0% PowerShell, 0% CMD).

Usage:
  python tools/build_release.py --target all
  python tools/build_release.py --target master
  python tools/build_release.py --target slave
  python tools/build_release.py --list-releases
  python tools/build_release.py --rollback v2.9.4_2026.12.02.01
  python tools/build_release.py --deploy-vps
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SRC_ROOT = Path(__file__).resolve().parent.parent
BUILD_DIR = Path(r"H:\CyberNexus_Build\cybernexus-os")
RELEASES_DIR = Path(r"H:\CyberNexus_Releases")
VERSION_FILE = SRC_ROOT / "VERSION.json"

CMAKE_EXE = shutil.which("cmake") or r"C:\Program Files\CMake\bin\cmake.exe"
CC_EXE = r"C:/msys64/ucrt64/bin/cc.exe"
CXX_EXE = r"C:/msys64/ucrt64/bin/c++.exe"

MASTER_TARGETS = [
    "cybernexus_master",
    "CyberNexus_Control_Center_Master",
    "CyberNexus_Vault_Admin",
]

SLAVE_TARGETS = [
    "cybernexus_slave",
    "CyberNexus_Control_Center",
    "CyberNexus_Setup_Stub",
    "mod_media_stream",
    "mod_network_qos",
    "mod_card_payment",
]

# Mapping: relative path under BUILD_DIR -> list of relative destination paths under SRC_ROOT
PUBLISH_MAP_MASTER: List[Tuple[str, List[str]]] = [
    ("cybernexus_master.exe", ["master/cybernexus_master.exe"]),
    ("CyberNexus_Vault_Admin.exe", ["CyberNexus_Vault_Admin.exe"]),
    ("master_launcher/CyberNexus_Control_Center.exe", ["master/CyberNexus_Control_Center.exe"]),
]

PUBLISH_MAP_SLAVE: List[Tuple[str, List[str]]] = [
    ("cybernexus_slave.exe", ["slave/cybernexus_slave.exe"]),
    ("CyberNexus_Control_Center.exe", ["CyberNexus_Control_Center.exe", "slave/CyberNexus_Control_Center.exe"]),
    ("CyberNexus_Setup_Stub.exe", ["master/CyberNexus_Setup_Stub.exe"]),
    ("modules/mod_media_stream/libmod_media_stream.dll", ["slave/modules/libmod_media_stream.dll"]),
    ("modules/mod_network_qos/libmod_network_qos.dll", ["slave/modules/libmod_network_qos.dll"]),
    ("modules/mod_card_payment/libmod_card_payment.dll", ["slave/modules/libmod_card_payment.dll"]),
]

SNAPSHOT_TRACKED_FILES: List[str] = [
    "master/cybernexus_master.exe",
    "master/CyberNexus_Control_Center.exe",
    "master/CyberNexus_Setup_Stub.exe",
    "master/build_manifest.json",
    "master/web/web_integrity.json",
    "CyberNexus_Control_Center.exe",
    "CyberNexus_Vault_Admin.exe",
    "slave/cybernexus_slave.exe",
    "slave/CyberNexus_Control_Center.exe",
    "slave/build_manifest.json",
    "slave/web/web_integrity.json",
    "slave/modules/libmod_media_stream.dll",
    "slave/modules/libmod_media_stream.dll.sig",
    "slave/modules/libmod_network_qos.dll",
    "slave/modules/libmod_network_qos.dll.sig",
    "slave/modules/libmod_card_payment.dll",
    "slave/modules/libmod_card_payment.dll.sig",
]


def run_direct(args: List[str], cwd: Optional[Path] = None, check: bool = True) -> subprocess.CompletedProcess:
    """Execute a binary directly with shell=False (never invokes CMD or PowerShell)."""
    return subprocess.run(
        args,
        cwd=str(cwd) if cwd else None,
        shell=False,
        check=check,
    )


def load_version() -> Dict[str, str]:
    if not VERSION_FILE.exists():
        raise FileNotFoundError(f"Missing {VERSION_FILE}")
    data = json.loads(VERSION_FILE.read_text(encoding="utf-8"))
    app_ver = str(data.get("app_version", "2.9.4")).strip()
    ota_ver = str(data.get("ota_version", datetime.datetime.now().strftime("%Y.%m.%d.01"))).strip()
    channel = str(data.get("channel", "stable")).strip()
    return {"app_version": app_ver, "ota_version": ota_ver, "channel": channel}


def parse_version_tuple(app_ver: str) -> Tuple[int, int, int, int]:
    nums = [int(x) for x in re.findall(r"\d+", app_ver)[:4]]
    while len(nums) < 4:
        nums.append(0)
    return nums[0], nums[1], nums[2], nums[3]


def sync_rc_version_info(ver: Dict[str, str]) -> None:
    """Stamp VS_VERSION_INFO in launcher/icons/*.rc from VERSION.json."""
    v1, v2, v3, v4 = parse_version_tuple(ver["app_version"])
    comma_ver = f"{v1},{v2},{v3},{v4}"
    dot_ver4 = f"{v1}.{v2}.{v3}.{v4}"
    app_ver = ver["app_version"]

    for rc_name in ("store_app.rc", "master_app.rc"):
        rc_path = SRC_ROOT / "launcher" / "icons" / rc_name
        if not rc_path.exists():
            continue
        text = rc_path.read_text(encoding="utf-8")
        new_text = re.sub(r"FILEVERSION\s+\d+,\d+,\d+,\d+", f"FILEVERSION {comma_ver}", text)
        new_text = re.sub(r"PRODUCTVERSION\s+\d+,\d+,\d+,\d+", f"PRODUCTVERSION {comma_ver}", new_text)
        new_text = re.sub(r'VALUE "FileVersion",\s*"[^"]+"', f'VALUE "FileVersion", "{dot_ver4}"', new_text)
        new_text = re.sub(r'VALUE "ProductVersion",\s*"[^"]+"', f'VALUE "ProductVersion", "{app_ver}"', new_text)
        if new_text != text:
            rc_path.write_text(new_text, encoding="utf-8")
            print(f"[VER] Updated {rc_path.name} -> {dot_ver4}")


def get_git_commit() -> str:
    git_exe = shutil.which("git")
    if not git_exe:
        return "unknown"
    try:
        res = subprocess.run(
            [git_exe, "-C", str(SRC_ROOT), "rev-parse", "--short=12", "HEAD"],
            shell=False,
            capture_output=True,
            text=True,
            check=False,
        )
        return res.stdout.strip() or "unknown"
    except Exception:
        return "unknown"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def ensure_cmake_configured() -> None:
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    if not (BUILD_DIR / "build.ninja").exists():
        print(f"[CMAKE] Configuring out-of-source build in {BUILD_DIR} ...")
        run_direct([
            CMAKE_EXE,
            "-S", str(SRC_ROOT),
            "-B", str(BUILD_DIR),
            "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_C_COMPILER={CC_EXE}",
            f"-DCMAKE_CXX_COMPILER={CXX_EXE}",
        ])


def copy_with_lock_check(src: Path, dst: Path) -> bool:
    if not src.exists():
        raise FileNotFoundError(f"Build output missing: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists() and src.stat().st_size == dst.stat().st_size and sha256_file(src) == sha256_file(dst):
        print(f"[SYNC] Up-to-date: {dst.relative_to(SRC_ROOT)}")
        return False
    try:
        shutil.copy2(src, dst)
        print(f"[SYNC] Copied: {src.name} -> {dst.relative_to(SRC_ROOT)} ({dst.stat().st_size:,} B)")
        return True
    except PermissionError as exc:
        raise RuntimeError(
            f"FILE LOCKED: Cannot overwrite '{dst}'. "
            f"Stop running process '{dst.name}' first and retry."
        ) from exc


def snapshot_current_release(label: str) -> Path:
    """Save a lightweight binary+signature snapshot to H:\\CyberNexus_Releases\\<label>."""
    snap_dir = RELEASES_DIR / label
    snap_dir.mkdir(parents=True, exist_ok=True)
    copied = 0
    for rel in SNAPSHOT_TRACKED_FILES:
        src = SRC_ROOT / rel
        if src.exists():
            dst = snap_dir / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)
            copied += 1
    meta = {
        "snapshot_label": label,
        "saved_at": datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        "file_count": copied,
        "source_root": str(SRC_ROOT),
    }
    (snap_dir / "snapshot_meta.json").write_text(
        json.dumps(meta, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    print(f"[SNAPSHOT] Saved {copied} files -> {snap_dir}")
    return snap_dir


def sign_all_dlls_and_web() -> None:
    master_exe = SRC_ROOT / "master" / "cybernexus_master.exe"
    if not master_exe.exists():
        raise FileNotFoundError(f"Master binary not found for ECDSA signing: {master_exe}")

    dll_dir = SRC_ROOT / "slave" / "modules"
    if dll_dir.is_dir():
        for dll in sorted(dll_dir.glob("*.dll")):
            print(f"[SIGN-DLL] ECDSA P-256 v2: {dll.name}")
            run_direct([str(master_exe), "--sign-dll", str(dll)], cwd=SRC_ROOT)

    gen_web_py = SRC_ROOT / "tools" / "generate_web_integrity.py"
    if gen_web_py.exists():
        print("[SIGN-WEB] Updating & ECDSA signing web_integrity.json ...")
        run_direct([sys.executable, str(gen_web_py)], cwd=SRC_ROOT)


def write_build_manifest(scope: str, ver: Dict[str, str], rel_files: List[str]) -> Path:
    now_str = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    commit = get_git_commit()
    files_info: Dict[str, Dict[str, object]] = {}
    for rel in rel_files:
        p = SRC_ROOT / rel
        if p.exists():
            files_info[rel] = {
                "size": p.stat().st_size,
                "sha256": sha256_file(p),
                "mtime": datetime.datetime.fromtimestamp(p.stat().st_mtime).strftime("%Y-%m-%d %H:%M:%S"),
            }
    manifest = {
        "scope": scope,
        "app_version": ver["app_version"],
        "ota_version": ver["ota_version"],
        "channel": ver["channel"],
        "git_commit": commit,
        "build_time": now_str,
        "build_dir": str(BUILD_DIR),
        "files": files_info,
    }
    out_path = SRC_ROOT / scope / "build_manifest.json"
    out_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"[MANIFEST] Wrote {out_path.relative_to(SRC_ROOT)} (v{ver['app_version']} / {ver['ota_version']} / {commit})")
    return out_path


def do_build_and_publish(target_group: str, jobs: int, skip_snapshot: bool) -> None:
    ver = load_version()
    sync_rc_version_info(ver)
    ensure_cmake_configured()

    targets: List[str] = []
    publish_maps: List[Tuple[str, List[str]]] = []
    if target_group in ("master", "all"):
        targets.extend(MASTER_TARGETS)
        publish_maps.extend(PUBLISH_MAP_MASTER)
    if target_group in ("slave", "all"):
        targets.extend(SLAVE_TARGETS)
        publish_maps.extend(PUBLISH_MAP_SLAVE)

    # 1. Pre-publish snapshot of previous release if it has an existing manifest
    if not skip_snapshot:
        prev_manifest = SRC_ROOT / "slave" / "build_manifest.json"
        if prev_manifest.exists():
            try:
                pm = json.loads(prev_manifest.read_text(encoding="utf-8"))
                prev_label = f"v{pm.get('app_version', 'prev')}_{pm.get('ota_version', 'backup')}"
            except Exception:
                prev_label = "prev_" + datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
        else:
            prev_label = "pre_" + datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
        if not (RELEASES_DIR / prev_label).exists():
            snapshot_current_release(prev_label)

    # 2. Build on H:\
    print(f"[BUILD] Building targets on {BUILD_DIR}: {', '.join(targets)}")
    run_direct([
        CMAKE_EXE,
        "--build", str(BUILD_DIR),
        "--target", *targets,
        "--config", "Release",
        "-j", str(jobs),
    ])

    # 3. Promote outputs from H:\ -> X:\
    for src_rel, dst_rels in publish_maps:
        src_path = BUILD_DIR / src_rel
        for dst_rel in dst_rels:
            copy_with_lock_check(src_path, SRC_ROOT / dst_rel)

    # 4. Sign DLLs + Web Integrity (ECDSA P-256 v2)
    if target_group in ("slave", "all"):
        sign_all_dlls_and_web()

    # 5. Write build_manifest.json
    if target_group in ("master", "all"):
        write_build_manifest("master", ver, [
            "master/cybernexus_master.exe",
            "master/CyberNexus_Control_Center.exe",
            "master/CyberNexus_Setup_Stub.exe",
            "CyberNexus_Vault_Admin.exe",
        ])
    if target_group in ("slave", "all"):
        write_build_manifest("slave", ver, [
            "slave/cybernexus_slave.exe",
            "slave/CyberNexus_Control_Center.exe",
            "CyberNexus_Control_Center.exe",
            "master/CyberNexus_Setup_Stub.exe",
            "slave/modules/libmod_media_stream.dll",
            "slave/modules/libmod_media_stream.dll.sig",
            "slave/modules/libmod_network_qos.dll",
            "slave/modules/libmod_network_qos.dll.sig",
            "slave/modules/libmod_card_payment.dll",
            "slave/modules/libmod_card_payment.dll.sig",
            "slave/web/web_integrity.json",
        ])

    # 6. Archive current release snapshot on H:\CyberNexus_Releases\v<app>_<ota>
    if not skip_snapshot:
        cur_label = f"v{ver['app_version']}_{ver['ota_version']}"
        snapshot_current_release(cur_label)

    print(f"\n[OK] BUILD & PUBLISH COMPLETE: v{ver['app_version']} ({ver['ota_version']}) | git={get_git_commit()}")


def do_list_releases() -> None:
    if not RELEASES_DIR.exists():
        print(f"[RELEASES] No releases directory yet: {RELEASES_DIR}")
        return
    snaps = sorted([p for p in RELEASES_DIR.iterdir() if p.is_dir()], key=lambda p: p.stat().st_mtime, reverse=True)
    if not snaps:
        print(f"[RELEASES] Empty: {RELEASES_DIR}")
        return
    print(f"Available release snapshots in {RELEASES_DIR}:")
    for s in snaps:
        meta_p = s / "snapshot_meta.json"
        saved_at = ""
        fc = 0
        if meta_p.exists():
            try:
                m = json.loads(meta_p.read_text(encoding="utf-8"))
                saved_at = m.get("saved_at", "")
                fc = m.get("file_count", 0)
            except Exception:
                pass
        print(f"  - {s.name:<30}  files={fc:<3}  saved_at={saved_at}")


def do_rollback(version_label: str) -> None:
    snap_dir = RELEASES_DIR / version_label
    if not snap_dir.is_dir():
        # Allow matching prefix like "v2.9.4"
        matches = [p for p in RELEASES_DIR.iterdir() if p.is_dir() and p.name.startswith(version_label)] if RELEASES_DIR.exists() else []
        if len(matches) == 1:
            snap_dir = matches[0]
        else:
            raise FileNotFoundError(f"Release snapshot '{version_label}' not found in {RELEASES_DIR}")

    restored = 0
    for rel in SNAPSHOT_TRACKED_FILES:
        src = snap_dir / rel
        if src.exists():
            dst = SRC_ROOT / rel
            copy_with_lock_check(src, dst)
            restored += 1
    print(f"[ROLLBACK] Restored {restored} files from {snap_dir}")


def do_deploy_vps(host: str, port: int, user: str) -> None:
    """Sync Master source from X:\\ to Linux VPS and compile in /opt/cybernexus-master/build (0% PowerShell/CMD)."""
    ssh_exe = shutil.which("ssh")
    scp_exe = shutil.which("scp")
    if not ssh_exe or not scp_exe:
        raise RuntimeError("OpenSSH client (ssh/scp) not found in PATH")

    ver = load_version()
    commit = get_git_commit()
    key_path = Path.home() / ".ssh" / "id_ed25519"
    ssh_base = [ssh_exe, "-p", str(port), "-o", "BatchMode=yes", "-o", "ConnectTimeout=15"]
    scp_base = [scp_exe, "-P", str(port), "-o", "BatchMode=yes", "-o", "ConnectTimeout=15"]
    if key_path.exists():
        ssh_base += ["-i", str(key_path)]
        scp_base += ["-i", str(key_path)]
    remote = f"{user}@{host}"

    # Upload VERSION.json, shared/, master/src/, master/web/ (giữ nguyên CMakeLists.txt Master-only trên VPS, KHÔNG đẩy slave/)
    vps_root = "/var/www/cybernexus-master"
    print(f"[VPS] Uploading Master source from {SRC_ROOT} -> {remote}:{vps_root}/ ...")
    run_direct(scp_base + [str(SRC_ROOT / "VERSION.json"), f"{remote}:{vps_root}/"])
    run_direct(scp_base + ["-r", str(SRC_ROOT / "shared"), f"{remote}:{vps_root}/"])
    run_direct(scp_base + ["-r", str(SRC_ROOT / "master" / "src"), f"{remote}:{vps_root}/master/"])
    run_direct(scp_base + ["-r", str(SRC_ROOT / "master" / "web"), f"{remote}:{vps_root}/master/"])

    remote_build_cmd = (
        "set -e; "
        f"mkdir -p {vps_root}/build; "
        f"cmake -S {vps_root} -B {vps_root}/build -DCMAKE_BUILD_TYPE=Release; "
        f"cmake --build {vps_root}/build --target cybernexus_master -j $(nproc); "
        "systemctl stop cybernexus-master || true; "
        f"cp {vps_root}/build/cybernexus_master {vps_root}/master/cybernexus_master; "
        f"printf '{{\"scope\":\"vps_master\",\"app_version\":\"{ver['app_version']}\",\"ota_version\":\"{ver['ota_version']}\",\"git_commit\":\"{commit}\"}}\\n' > {vps_root}/master/build_manifest.json; "
        "systemctl start cybernexus-master; "
        "systemctl is-active cybernexus-master"
    )
    print(f"[VPS] Building & restarting cybernexus-master on {host} ...")
    run_direct(ssh_base + [remote, remote_build_cmd])
    print(f"[VPS] DEPLOY COMPLETE: v{ver['app_version']} ({ver['ota_version']}) | git={commit}")


def main() -> int:
    parser = argparse.ArgumentParser(description="CyberNexus OS Zero-PowerShell/Zero-CMD Build & Release Manager")
    parser.add_argument("--target", choices=["master", "slave", "all"], help="Build & publish target group")
    parser.add_argument("--jobs", type=int, default=4, help="Parallel build jobs (default: 4)")
    parser.add_argument("--no-snapshot", action="store_true", help="Skip saving snapshot to H:\\CyberNexus_Releases")
    parser.add_argument("--list-releases", action="store_true", help="List saved release snapshots on H:\\")
    parser.add_argument("--rollback", metavar="VERSION", help="Restore binaries from H:\\CyberNexus_Releases\\<VERSION>")
    parser.add_argument("--deploy-vps", action="store_true", help="Sync source & compile Master on Linux VPS")
    parser.add_argument("--vps-host", default="162.4.176.78")
    parser.add_argument("--vps-port", type=int, default=24700)
    parser.add_argument("--vps-user", default="root")
    args = parser.parse_args()

    try:
        if args.list_releases:
            do_list_releases()
            return 0
        if args.rollback:
            do_rollback(args.rollback)
            return 0
        if args.target:
            do_build_and_publish(args.target, args.jobs, args.no_snapshot)
        if args.deploy_vps:
            do_deploy_vps(args.vps_host, args.vps_port, args.vps_user)
        if not (args.target or args.deploy_vps):
            parser.print_help()
        return 0
    except Exception as exc:
        print(f"[ERROR] {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
