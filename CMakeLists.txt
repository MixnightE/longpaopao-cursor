cmake_minimum_required(VERSION 3.20)
project(LongPaopaoCursor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SHU_SOURCES src/main.cpp)
set(SHU_LIBS user32 gdi32 shell32 psapi winmm dwmapi)

function(configure_shu_target target_name is_gui)
    target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(${target_name} PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
    )
    target_link_libraries(${target_name} PRIVATE ${SHU_LIBS})

    if(is_gui)
        target_compile_definitions(${target_name} PRIVATE SHUBEAN_DESKTOP_ONLY)
    endif()

    if(MSVC)
        target_compile_options(${target_name} PRIVATE /utf-8 /O2 /Oi /Ot /Gy /Gw /fp:fast /arch:AVX2 /W3)
        if(is_gui)
            target_link_options(${target_name} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /OPT:REF /OPT:ICF)
        else()
            target_link_options(${target_name} PRIVATE /SUBSYSTEM:CONSOLE)
        endif()
    else()
        target_compile_options(${target_name} PRIVATE -O3 -ffast-math -mavx2 -Wall -Wextra -Wno-unused-parameter)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            target_compile_options(${target_name} PRIVATE -finput-charset=UTF-8 -fexec-charset=UTF-8)
            # GCC does not keep the Win64 stack 32-byte aligned (GCC bug 54412), so aligned AVX moves can crash.
            # Needs binutils 2.38+.
            target_compile_options(${target_name} PRIVATE -Wa,-muse-unaligned-vector-move)
        endif()
        target_link_options(${target_name} PRIVATE -static -static-libgcc -static-libstdc++)
        if(is_gui)
            target_link_options(${target_name} PRIVATE -mwindows)
        endif()
    endif()
endfunction()

# Desktop GUI binary (double-click to run, no console window, with embedded Shu Bean icon & version info)
add_executable(ShuBeanCursorDesktop ${SHU_SOURCES} res/shubean.rc)
configure_shu_target(ShuBeanCursorDesktop TRUE)

# CLI binary (supports --benchmark and --preview-sheet)
add_executable(ShuBeanCursor ${SHU_SOURCES})
configure_shu_target(ShuBeanCursor FALSE)
