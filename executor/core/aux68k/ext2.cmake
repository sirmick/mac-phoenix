# Patch only the build copies. Fail on drift from the pinned lwext4 b2d8fe0.
function(ext2_patch unit match replacement)
    set(source "${LWEXT4}/src/${unit}.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" code)
    string(FIND "${code}" "${match}" first)
    string(FIND "${code}" "${match}" last REVERSE)
    if(first EQUAL -1 OR NOT first EQUAL last)
        message(FATAL_ERROR "Expected one lwext4 b2d8fe0 match in ${source}. Review ${match}")
    endif()
    string(REPLACE "${match}" "${replacement}" code "${code}")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${unit}.c" CONTENT "${code}")
endfunction()

# ext4_path_check must inspect the delimiter after a full-length name.
ext2_patch(ext4 "for (i = 0; i < EXT4_DIRECTORY_FILENAME_LEN; ++i)"
                "for (i = 0; i <= EXT4_DIRECTORY_FILENAME_LEN; ++i)")

# ext4_bcache_free leaves failed write-through buffers dirty but unlisted.
# Queue them like delayed writes so ext4_cache_flush retries and reports EIO.
ext2_patch(ext4_bcache "ext4_block_flush_buf(bc->bdev, buf);
				ext4_bcache_clear_flag(buf, BC_FLUSH);"
                       "if (ext4_block_flush_buf(bc->bdev, buf))
					ext4_bcache_insert_dirty_node(bc, buf);
				ext4_bcache_clear_flag(buf, BC_FLUSH);")

# Explicit allowlist. In particular do not link ext4_extent.c or ext4_xattr.c.
add_library(ext2 STATIC "${CMAKE_CURRENT_BINARY_DIR}/ext4.c" "${CMAKE_CURRENT_BINARY_DIR}/ext4_bcache.c")
foreach(unit ext4_balloc ext4_bitmap ext4_block_group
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
