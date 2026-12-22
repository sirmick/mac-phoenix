cmake_minimum_required(VERSION 3.10)

# Configured on its own with Retro68's toolchain file, this builds the
# same tests as a 68k Mac application ("tests"), to run on a real System
# (tests/test_toolbox_suite.sh).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ExecutorToolboxTests C CXX)
endif()

function(add_compilefail_tests filename)
    configure_file(${filename} ${CMAKE_BINARY_DIR}/${filename}.junk)
    file(READ ${filename} text)
    string(REGEX MATCHALL "#ifdef COMPILEFAIL_[a-zA-Z0-9_]+" ifdefs ${text})
    get_filename_component(base ${filename} NAME)
    string(REGEX REPLACE "\\.[^.]*$" "" base ${base})

    foreach(ifdef ${ifdefs})
        string(REPLACE "#ifdef COMPILEFAIL_" "" testcase ${ifdef})

        set(target compilefail_${base}_${testcase})
        add_library(${target} EXCLUDE_FROM_ALL ${filename})
        target_compile_definitions(${target} PRIVATE -DCOMPILEFAIL -DCOMPILEFAIL_${testcase})

        target_link_libraries(${target} gtest romlib executor_platform_glue)
        target_compile_definitions(${target} PRIVATE -DEXECUTOR)
    
        add_test(NAME executor.compilefail.${base}.${testcase}
            COMMAND ${CMAKE_COMMAND} --build . --target ${target} --config $<CONFIGURATION>
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(executor.compilefail.${base}.${testcase} PROPERTIES WILL_FAIL TRUE LABELS executor)
    endforeach()

    set(target compilefail_${base}_preamble)
    add_library(${target} EXCLUDE_FROM_ALL ${filename})
    target_compile_definitions(${target} PRIVATE -DCOMPILEFAIL)

    target_link_libraries(${target} gtest romlib executor_platform_glue)
    target_compile_definitions(${target} PRIVATE -DEXECUTOR)

    add_test(NAME executor.compilefail.${base}_preamble
        COMMAND ${CMAKE_COMMAND} --build . --target ${target} --config $<CONFIGURATION>
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

endfunction()

set(NATIVE_TEST_SOURCES
        files_internal.cpp guestvalues.cpp cpu.cpp
        sane.cpp
        localvolume_macbinary.cpp
        typeselect.cpp datetime.cpp numformat.cpp textedit.cpp sysheap.cpp memorymgr.cpp fullheap.cpp
        sysroutines.cpp resprivate.cpp unknownselectors.cpp folders.cpp cursordev.cpp dialogs.cpp printing.cpp displaymode.cpp
        aehdlr.cpp stdclib.cpp
        aedesc.cpp aeresolve.cpp appleevents_upstream.cpp
        hfsplus_unicode.cpp hfsplus_volume.cpp hfs_volume.cpp image_io.cpp
        exports.cpp cfm.cpp gestalt.cpp timemgr.cpp menus85.cpp widemath.cpp qtmath.cpp qtgroundwork.cpp icm.cpp movies.cpp inflate.cpp ot_memory.cpp inputsprocket.cpp nameregistry.cpp hidpi_layout.cpp appearance.cpp sound.cpp sounddecode.cpp
        # Native-only: drives the .IPP driver through the Device Manager.
        # The dual-mode ABI comparison against Apple's headers belongs in
        # TEST_SOURCES later, once the Retro68 side has MacTCP.h.
        mactcp.cpp
    )

# Windows: mactcp.cpp's compat.h (PSTR) clashes with windows.h, which
# DeviceMgr.h pulls in there; the Windows build has no network anyway.
if(WIN32)
    list(REMOVE_ITEM NATIVE_TEST_SOURCES mactcp.cpp)
endif()

set(TEST_SOURCES
        files.cpp quickdraw.cpp listmgr.cpp resources.cpp events.cpp commtoolbox.cpp segment.cpp windows.cpp standardfile.cpp
        # Dual-mode on purpose: natively this checks the generated
        # headers against defs/MacTCP.yaml, and under Retro68 -- built
        # against Apple's Universal Interfaces rather than generated
        # CIncludes -- it checks the documented ABI against Apple's.
        # Compiles to nothing where there is no MacTCP.h.
        mactcp_abi.cpp
    )
if(CMAKE_SYSTEM_NAME STREQUAL Retro68)
    list(APPEND TEST_SOURCES
            sane.cpp
        )
endif()


if(CMAKE_SYSTEM_NAME MATCHES Retro.*)
    #add_subdirectory(googletest)
    #target_link_libraries(tests gtest)

    set(GTEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../core/third_party/googletest")
    include_directories("${GTEST_DIR}/include")
    include_directories("${GTEST_DIR}")
    add_definitions( -DGTEST_HAS_STREAM_REDIRECTION=0 -DGTEST_HAS_POSIX_RE=0 -DPATH_MAX=256)

    add_application(tests
        ${TEST_SOURCES} 
        main.cpp ${GTEST_DIR}/src/gtest-all.cc size.r)
    # One CODE segment. With Retro68's default segment map the tests land in
    # a ~1 MB segment that came out of the loader corrupted on both the real
    # System and Executor. Single-segment builds still crash in a way that
    # depends on code layout (WIP, see tests/test_toolbox_suite.sh).
    set_target_properties(tests PROPERTIES LINK_FLAGS "-Wl,-gc-sections -Wl,--mac-single")

    # Second application from the same sources, built against RetroConsole so
    # that output goes to the text console instead of being redirected to "out".
    add_application(tests_console CONSOLE
        ${TEST_SOURCES}
        main.cpp ${GTEST_DIR}/src/gtest-all.cc size.r)
    target_compile_definitions(tests_console PRIVATE -DUSE_CONSOLE)
    set_target_properties(tests_console PROPERTIES LINK_FLAGS "-Wl,-gc-sections")
else()
    include(GoogleTest)

    add_executable(executor_tests
        ${TEST_SOURCES}
        ${NATIVE_TEST_SOURCES}
        main_executor.cpp)

    target_link_libraries(executor_tests gtest romlib executor_platform_glue)

    # hfsplus_volume.cpp mounts the long-name fixture (made on Mac OS 9.0.4)
    set(HFSPLUS_FIXTURE ${CMAKE_CURRENT_BINARY_DIR}/fixtures/longnames.img)
    add_custom_command(OUTPUT ${HFSPLUS_FIXTURE}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/fixtures
        COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfsplus/longnames.img.gz
                -DOUT=${HFSPLUS_FIXTURE} -P ${CMAKE_CURRENT_SOURCE_DIR}/gunzip.cmake
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfsplus/longnames.img.gz)
    # ... and writes to a copy of the blank one (mkfs.hfsplus)
    set(HFSPLUS_BLANK ${CMAKE_CURRENT_BINARY_DIR}/fixtures/blank-64m.img)
    add_custom_command(OUTPUT ${HFSPLUS_BLANK}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/fixtures
        COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfsplus/blank-64m.img.gz
                -DOUT=${HFSPLUS_BLANK} -P ${CMAKE_CURRENT_SOURCE_DIR}/gunzip.cmake
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfsplus/blank-64m.img.gz)
    # ... and an HFSX one (mkfs.hfsplus -s)
    set(HFSX_BLANK ${CMAKE_CURRENT_BINARY_DIR}/fixtures/blank-hfsx-64m.img)
    add_custom_command(OUTPUT ${HFSX_BLANK}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/fixtures
        COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfsplus/blank-hfsx-64m.img.gz
                -DOUT=${HFSX_BLANK} -P ${CMAKE_CURRENT_SOURCE_DIR}/gunzip.cmake
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfsplus/blank-hfsx-64m.img.gz)
    # hfs_volume.cpp: a blank HFS floppy (hformat)
    set(HFS_BLANK ${CMAKE_CURRENT_BINARY_DIR}/fixtures/blank-hfs-1440k.img)
    add_custom_command(OUTPUT ${HFS_BLANK}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/fixtures
        COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfs/blank-1440k.img.gz
                -DOUT=${HFS_BLANK} -P ${CMAKE_CURRENT_SOURCE_DIR}/gunzip.cmake
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/hfs/blank-1440k.img.gz)
    add_custom_target(executor_hfsplus_fixtures DEPENDS ${HFSPLUS_FIXTURE} ${HFSPLUS_BLANK} ${HFSX_BLANK} ${HFS_BLANK})
    add_dependencies(executor_tests executor_hfsplus_fixtures)
    target_compile_definitions(executor_tests PRIVATE EXECUTOR_HFSPLUS_FIXTURE="${HFSPLUS_FIXTURE}"
                                                      EXECUTOR_HFSPLUS_BLANK="${HFSPLUS_BLANK}"
                                                      EXECUTOR_HFSX_BLANK="${HFSX_BLANK}"
                                                      EXECUTOR_HFS_BLANK="${HFS_BLANK}")
    if(EMSCRIPTEN)
        # Under node: the host's files, as natively. Its static data (more
        # with -DEXECUTOR_SKIA=ON) and the 8MB stack outgrew the default
        # 16MB initial memory.
        target_link_options(executor_tests PRIVATE -sNODERAWFS=1 -sINITIAL_MEMORY=64MB)
    endif()
    target_compile_definitions(executor_tests PRIVATE -DEXECUTOR)
    # The export tables, for tools/macdecode/libraries.py (exports.cpp).
    target_compile_definitions(executor_tests PRIVATE
        EXECUTOR_EXPORTS_OUT="${CMAKE_BINARY_DIR}/executor-exports.json")
    target_compile_definitions(executor_tests PRIVATE EXECUTOR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_compile_options(executor_tests PRIVATE -Wno-multichar -fno-delete-null-pointer-checks)
    phoenix_exempt_from_hardening(executor_tests)

    gtest_discover_tests(executor_tests
        TEST_PREFIX "executor."
        PROPERTIES LABELS executor
        DISCOVERY_TIMEOUT 30)

    # Private disk and a long run. Build only on explicit request.
    add_executable(executor_aux_gcc EXCLUDE_FROM_ALL aux_gcc.cpp)
    target_link_libraries(executor_aux_gcc executor-host executor_platform_glue)
    phoenix_exempt_from_hardening(executor_aux_gcc)
    if(EMSCRIPTEN)
        # A single worker reads the supplied File. No browser disk upload.
        target_link_options(executor_aux_gcc PRIVATE -lworkerfs.js
            -sEXPORTED_RUNTIME_METHODS=FS,WORKERFS -sENVIRONMENT=worker)
    endif()

    add_executable(executor_aux_tests aux68k.cpp)
    if(EXECUTOR_LWEXT4 AND NOT EMSCRIPTEN)
        target_compile_definitions(executor_aux_tests PRIVATE EXECUTOR_TEST_EXT2=1)
        target_link_libraries(executor_aux_tests ext2)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            target_compile_definitions(executor_aux_tests PRIVATE AUX_EXT2_FAULTS=1)
            target_link_options(executor_aux_tests PRIVATE "LINKER:--wrap=ext4_device_register"
                "LINKER:--wrap=ext4_raw_inode_fill"
                "LINKER:--wrap=ext4_dir_iterator_init" "LINKER:--wrap=ext4_dir_iterator_next")
        endif()
    endif()
    target_link_libraries(executor_aux_tests gtest executor-host executor_platform_glue)
    phoenix_exempt_from_hardening(executor_aux_tests)
    gtest_discover_tests(executor_aux_tests TEST_PREFIX "executor."
        PROPERTIES LABELS executor TIMEOUT 15 DISCOVERY_TIMEOUT 30)

    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME executor.aux_bridge
            COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tools/aux311/test_bridge.py)
        set_tests_properties(executor.aux_bridge PROPERTIES SKIP_RETURN_CODE 77 LABELS executor)
        add_test(NAME executor.AuxScheduler.FpuSliceOverrun
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/aux_watchdog.py
                    ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:executor_aux_tests>)
        set_tests_properties(executor.AuxScheduler.FpuSliceOverrun PROPERTIES
            LABELS "executor;xfail" TIMEOUT 15 SKIP_RETURN_CODE 77)
    endif()

    # executor/host's overlays against executor/server's (host/overlay.h)
    add_executable(executor_overlay_tests overlay.cpp)
    target_link_libraries(executor_overlay_tests gtest gtest_main executor-host executor_platform_glue)
    target_compile_definitions(executor_overlay_tests PRIVATE EXECUTOR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_compile_features(executor_overlay_tests PRIVATE cxx_std_17)
    phoenix_exempt_from_hardening(executor_overlay_tests)
    if(EMSCRIPTEN)
        # the fixtures are the host's files, as executor_tests' are
        target_link_options(executor_overlay_tests PRIVATE -sNODERAWFS=1)
    endif()
    gtest_discover_tests(executor_overlay_tests
        TEST_PREFIX "executor."
        PROPERTIES LABELS executor
        DISCOVERY_TIMEOUT 30)

    add_compilefail_tests(guestvalues.compfail.cpp)

    set_property(DIRECTORY
        APPEND PROPERTY TEST_INCLUDE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/test-properties.cmake"
    )
    target_compile_features(executor_tests PRIVATE cxx_std_17)

    # The HFS+ reader against hfsfuse's hfsdump, and the short names
    # against Mac OS 9.0.4's (docs/executor/HFSPlus.md); 77 without hfsdump.
    if(TARGET hfsplus_dump)
        add_test(NAME executor.hfsplus_reader
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_hfsplus_reader.py
                    --dump $<TARGET_FILE:hfsplus_dump>)
        set_tests_properties(executor.hfsplus_reader PROPERTIES
            LABELS executor TIMEOUT 300 SKIP_RETURN_CODE 77)
        # The HFS+ writer: scripted changes on blank volumes, then
        # fsck.hfsplus (docker) and hfsdump against a model; 77 without them.
        add_test(NAME executor.hfsplus_writer
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_hfsplus_writer.py
                    --dump $<TARGET_FILE:hfsplus_dump>)
        set_tests_properties(executor.hfsplus_writer PROPERTIES
            LABELS executor TIMEOUT 1200 SKIP_RETURN_CODE 77)
        # The File Manager on HFS+ volumes: VolDump's dumps on Executor
        # against Mac OS 9.0.4's; 77 without tests-7.5.5.
        if(TARGET mac-phoenix)
            add_test(NAME executor.hfsplus_volume
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_hfsplus_volume.py
                        --dump $<TARGET_FILE:hfsplus_dump>)
            set_tests_properties(executor.hfsplus_volume PROPERTIES
                LABELS "executor;guest" TIMEOUT 300 SKIP_RETURN_CODE 77
                ENVIRONMENT "MACPHOENIX_EMULATOR=$<TARGET_FILE:mac-phoenix>")
            # The File Manager writing to an HFS+ volume: VolWrite and VolDump
            # on Executor against Mac OS 9.0.4's; fsck.hfsplus on the result.
            add_test(NAME executor.hfsplus_write
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_hfsplus_write.py
                        --dump $<TARGET_FILE:hfsplus_dump>)
            set_tests_properties(executor.hfsplus_write PROPERTIES
                LABELS "executor;guest" TIMEOUT 400 SKIP_RETURN_CODE 77
                ENVIRONMENT "MACPHOENIX_EMULATOR=$<TARGET_FILE:mac-phoenix>")
            # Mac OS 9.0's HFS Plus APIs (fsref.cpp): FSRefTest against 9.0.4's
            add_test(NAME executor.hfsplus_fsref
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_hfsplus_fsref.py)
            set_tests_properties(executor.hfsplus_fsref PROPERTIES
                LABELS "executor;guest" TIMEOUT 800 SKIP_RETURN_CODE 77
                ENVIRONMENT "MACPHOENIX_EMULATOR=$<TARGET_FILE:mac-phoenix>")
            # A real application on an HFS+ volume: SimpleText saves, opens
            # and saves again a note; its forks and fsck.hfsplus checked.
            add_test(NAME executor.hfsplus_app
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_hfsplus_app.py
                        --dump $<TARGET_FILE:hfsplus_dump>)
            set_tests_properties(executor.hfsplus_app PROPERTIES
                LABELS "executor;guest" TIMEOUT 300 SKIP_RETURN_CODE 77
                ENVIRONMENT "MACPHOENIX_EMULATOR=$<TARGET_FILE:mac-phoenix>")
            # Executor's System from an HFS+ image (hfs_sideload.cpp)
            add_test(NAME executor.hfsplus_sideload
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_hfsplus_sideload.py
                        --emulator $<TARGET_FILE:mac-phoenix> --dump $<TARGET_FILE:hfsplus_dump>)
            set_tests_properties(executor.hfsplus_sideload PROPERTIES
                LABELS executor TIMEOUT 120)
        endif()
    endif()
endif()
