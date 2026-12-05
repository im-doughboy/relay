# libsmb2 (LGPL 2.1 or later): SMB shares in Your own media, on computers and
# the TV alike. Built from a fixed commit, checked against its SHA-256: its
# 6.0.0 release doesn't build with MinGW, and later commits fix that.
# Only the client library: no Kerberos (name and password, or a guest), no
# utilities or extras.
include(FetchContent)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(BUILD_SHARED_LIBS OFF)
foreach(opt ENABLE_EXAMPLES ENABLE_UTILS ENABLE_LIBKRB5 ENABLE_GSSAPI ENABLE_LIBDCERPC ENABLE_LIBQUIC ENABLE_RDMA)
    set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
# Built into Relay, not installed with it: libsmb2's own install rules put its
# headers and pkg-config file in the system's folders (/usr/local on a Mac,
# Program Files on Windows), where packaging can't or shouldn't write, and its
# library beside Relay. CMake 3.28 and later leave them out.
set(smb2_not_installed "")
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
    set(smb2_not_installed EXCLUDE_FROM_ALL)
endif()
FetchContent_Declare(libsmb2
    URL https://github.com/sahlberg/libsmb2/archive/306b5ddd8d6048d9d77e1ae194b12abe617f156e.tar.gz
    URL_HASH SHA256=959449ea7e743c1393b523a6b3c17d98c0ac49b5f6ca2e3f4205b75c809ee605
    ${smb2_not_installed})
FetchContent_MakeAvailable(libsmb2)
set_target_properties(smb2 PROPERTIES POSITION_INDEPENDENT_CODE ON)
