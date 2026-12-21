# Explicit allowlist. In particular do not link ext4_extent.c or ext4_xattr.c.
add_library(ext2 STATIC)
foreach(unit ext4 ext4_balloc ext4_bcache ext4_bitmap ext4_block_group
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
