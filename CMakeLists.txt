cmake_minimum_required(VERSION 3.16)
project(CYBERNEXUS_OS LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT WIN32)
    find_package(Threads REQUIRED)
    find_package(OpenSSL REQUIRED)
endif()

# Include Directories
include_directories(
    shared/include
    master/src
    slave/src
)

# Common Compiler Options
if(MSVC)
    add_compile_options(/O2 /EHsc /utf-8 /wd4996)
else()
    set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
    set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
    add_compile_options(-Wall -O2)
    if(MINGW)
        add_link_options(-static -static-libgcc -static-libstdc++)
    endif()
endif()

# Shared Common Sources
set(SHARED_SRCS
    shared/src/sqlite3.c
    shared/src/pos_bcrypt.c
    shared/src/db.cpp
    shared/src/auth.cpp
    shared/src/body_parser.cpp
    shared/src/PluginManager.cpp
)

# ========================================================
# 1. TARGET MASTER: cybernexus_master.exe
# Dành riêng cho SuperAdmin & Máy chủ Cloud SaaS trung tâm
# ========================================================
set(MASTER_SRCS
    ${SHARED_SRCS}
    master/src/master_license.cpp
    master/src/master_handlers.cpp
    master/src/master_haas_handlers.cpp
    master/src/master_partner_handlers.cpp
    master/src/master_cluster_handlers.cpp
    master/src/main_master.cpp
)

add_executable(cybernexus_master ${MASTER_SRCS})
target_compile_definitions(cybernexus_master PRIVATE CYBERNEXUS_ROLE_MASTER=1 CPPHTTPLIB_OPENSSL_SUPPORT=1)
set_source_files_properties(shared/src/sqlite3.c shared/src/pos_bcrypt.c PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_precompile_headers(cybernexus_master PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/master/src/master_pch.hpp")

if(WIN32)
    target_sources(cybernexus_master PRIVATE launcher/icons/master_app.rc)
    target_link_libraries(cybernexus_master PRIVATE ssl crypto ws2_32 crypt32 wsock32 iphlpapi winhttp bcrypt)
    if(MINGW)
        target_link_options(cybernexus_master PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
else()
    target_link_libraries(cybernexus_master PRIVATE Threads::Threads OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS})
endif()

# ========================================================
# 2. TARGET SLAVE: cybernexus_slave.exe
# Dành cho máy trạm POS / KDS tại quán (Edge Node)
# Hoàn toàn KHÔNG chứa mã nguồn Super Admin
# ========================================================
set(SLAVE_SRCS
    ${SHARED_SRCS}
    slave/src/slave_license.cpp
    slave/src/slave_license_handlers.cpp
    slave/src/slave_handlers.cpp
    slave/src/slave_hr_handlers.cpp
    slave/src/slave_finance_reports_handlers.cpp
    slave/src/slave_order_handlers.cpp
    slave/src/slave_dot6_handlers.cpp
    slave/src/main_slave.cpp
)

add_executable(cybernexus_slave ${SLAVE_SRCS})
target_compile_definitions(cybernexus_slave PRIVATE CYBERNEXUS_ROLE_SLAVE=1 CPPHTTPLIB_OPENSSL_SUPPORT=1)

if(WIN32)
    target_sources(cybernexus_slave PRIVATE launcher/icons/store_app.rc)
    target_link_libraries(cybernexus_slave PRIVATE ssl crypto ws2_32 crypt32 wsock32 iphlpapi winhttp bcrypt winspool)
    if(MINGW)
        target_link_options(cybernexus_slave PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
else()
    target_link_libraries(cybernexus_slave PRIVATE Threads::Threads OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS})
endif()

# ========================================================
# 3. Dynamic Sub-Modules (3 Plugin DLL đang hoạt động)
# ========================================================
add_subdirectory(modules/mod_network_qos)
add_subdirectory(modules/mod_media_stream)
add_subdirectory(modules/mod_card_payment)

# ========================================================
# 4. TARGET CONTROL CENTER: CyberNexus_Control_Center.exe (Windows GUI)
# ========================================================
if(WIN32)
    add_executable(CyberNexus_Control_Center WIN32
        shared/src/sqlite3.c
        shared/src/pos_bcrypt.c
        shared/src/db.cpp
        shared/src/auth.cpp
        launcher/CyberNexusControlCenter.cpp
        launcher/icons/store_app.rc
    )
    target_compile_definitions(CyberNexus_Control_Center PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT=1)
    target_link_libraries(CyberNexus_Control_Center PRIVATE ssl crypto ws2_32 crypt32 bcrypt wsock32 iphlpapi shell32 psapi)
    if(MINGW)
        target_link_options(CyberNexus_Control_Center PRIVATE -municode -mwindows -static -static-libgcc -static-libstdc++)
    endif()

    add_executable(CyberNexus_Control_Center_Master WIN32
        shared/src/sqlite3.c
        shared/src/pos_bcrypt.c
        shared/src/db.cpp
        shared/src/auth.cpp
        launcher/CyberNexusControlCenter.cpp
        launcher/icons/master_app.rc
    )
    set_target_properties(CyberNexus_Control_Center_Master PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/master_launcher"
        OUTPUT_NAME "CyberNexus_Control_Center"
    )
    target_compile_definitions(CyberNexus_Control_Center_Master PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT=1)
    target_link_libraries(CyberNexus_Control_Center_Master PRIVATE ssl crypto ws2_32 crypt32 bcrypt wsock32 iphlpapi shell32 psapi)
    if(MINGW)
        target_link_options(CyberNexus_Control_Center_Master PRIVATE -municode -mwindows -static -static-libgcc -static-libstdc++)
    endif()

    add_executable(CyberNexus_Setup_Stub WIN32
        launcher/CyberNexusSetupStub.cpp
        launcher/icons/store_app.rc
    )
    target_link_libraries(CyberNexus_Setup_Stub PRIVATE shell32 ole32 oleaut32 uuid comctl32 gdi32 advapi32)
    if(MINGW)
        target_link_options(CyberNexus_Setup_Stub PRIVATE -municode -mwindows -static -static-libgcc -static-libstdc++)
    endif()

    add_executable(CyberNexus_Vault_Admin WIN32
        shared/src/sqlite3.c
        shared/src/pos_bcrypt.c
        shared/src/db.cpp
        shared/src/auth.cpp
        launcher/CyberNexusVaultAdmin.cpp
        launcher/icons/vault_app.rc
    )
    target_link_libraries(CyberNexus_Vault_Admin PRIVATE ws2_32 crypt32 wsock32 shell32)
    if(MINGW)
        target_link_options(CyberNexus_Vault_Admin PRIVATE -municode -mwindows -static -static-libgcc -static-libstdc++)
    endif()

    # Zero-PowerShell / Zero-CMD CMake publish target (promotes built binaries from H:\ to source tree)
    add_custom_target(publish_release
        DEPENDS cybernexus_master cybernexus_slave CyberNexus_Control_Center CyberNexus_Control_Center_Master CyberNexus_Setup_Stub CyberNexus_Vault_Admin mod_media_stream mod_network_qos mod_card_payment
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:cybernexus_master> "${CMAKE_SOURCE_DIR}/master/cybernexus_master.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:cybernexus_slave> "${CMAKE_SOURCE_DIR}/slave/cybernexus_slave.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:CyberNexus_Control_Center> "${CMAKE_SOURCE_DIR}/CyberNexus_Control_Center.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:CyberNexus_Control_Center> "${CMAKE_SOURCE_DIR}/slave/CyberNexus_Control_Center.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:CyberNexus_Control_Center_Master> "${CMAKE_SOURCE_DIR}/master/CyberNexus_Control_Center.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:CyberNexus_Setup_Stub> "${CMAKE_SOURCE_DIR}/master/CyberNexus_Setup_Stub.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:CyberNexus_Vault_Admin> "${CMAKE_SOURCE_DIR}/CyberNexus_Vault_Admin.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:mod_media_stream> "${CMAKE_SOURCE_DIR}/slave/modules/libmod_media_stream.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:mod_network_qos> "${CMAKE_SOURCE_DIR}/slave/modules/libmod_network_qos.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:mod_card_payment> "${CMAKE_SOURCE_DIR}/slave/modules/libmod_card_payment.dll"
        COMMENT "Publishing CyberNexus release binaries from build dir to source tree (Zero PowerShell/CMD)"
    )
endif()
