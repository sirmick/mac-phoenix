# At b2d8fe0 ext4_path_check stops one byte before the slash or NUL
# following a full-length name. Patch only the build copy until upstream
# accepts that delimiter. Recheck this loop when updating lwext4.
set(ext4_source "${LWEXT4}/src/ext4.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ext4_source}")
file(READ "${ext4_source}" ext4_code)
set(loop "for (i = 0; i < EXT4_DIRECTORY_FILENAME_LEN; ++i)")
string(FIND "${ext4_code}" "${loop}" first)
string(FIND "${ext4_code}" "${loop}" last REVERSE)
if(first EQUAL -1 OR NOT first EQUAL last)
    message(FATAL_ERROR "Expected one lwext4 b2d8fe0 filename loop in ${ext4_source}. Review ext4_path_check.")
endif()
string(REPLACE "${loop}" "for (i = 0; i <= EXT4_DIRECTORY_FILENAME_LEN; ++i)" ext4_code "${ext4_code}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ext4.c" CONTENT "${ext4_code}")

# Explicit allowlist. In particular do not link ext4_extent.c or ext4_xattr.c.
add_library(ext2 STATIC "${CMAKE_CURRENT_BINARY_DIR}/ext4.c")
foreach(unit ext4_balloc ext4_bcache ext4_bitmap ext4_block_group
        ext4_blockdev ext4_crc32 ext4_debug ext4_dir ext4_dir_idx ext4_fs
        ext4_hash ext4_ialloc ext4_inode ext4_super ext4_trans)
    target_sources(ext2 PRIVATE "${LWEXT4}/src/${unit}.c")
endforeach()
target_include_directories(ext2 PUBLIC "${LWEXT4}/include")
target_compile_definitions(ext2 PUBLIC CONFIG_USE_DEFAULT_CFG=1 CONFIG_EXT_FEATURE_SET_LVL=2
    CONFIG_JOURNALING_ENABLE=0 CONFIG_XATTR_ENABLE=0 CONFIG_EXTENTS_ENABLE=0
    CONFIG_DEBUG_PRINTF=0 CONFIG_DEBUG_ASSERT=0)
target_compile_options(ext2 PRIVATE -Os)
if(EMSCRIPTEN AND EXECUTOR_AUX_THREADS)
    target_compile_options(ext2 PRIVATE -pthread)
endif()
