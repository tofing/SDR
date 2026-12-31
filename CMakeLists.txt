cmake_minimum_required(VERSION 3.16)
project(SDR LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(WITH_PLUTO "Build SoapySDR programs (Linux)" OFF)
option(BUILD_GUI "Build the SDL2 / ImGui / ImPlot dashboard (Linux)" OFF)
if(BUILD_GUI)
    set(WITH_PLUTO ON)
endif()

add_executable(receiver src/receiver.cpp)
include(CTest)
if(BUILD_TESTING)
    add_test(NAME receiver_offline COMMAND receiver offline)
    add_test(NAME symbol_cfo COMMAND receiver symbols)
    foreach(mod IN ITEMS bpsk qpsk)
        add_executable(check_${mod} tests/check_${mod}.c)
        if(UNIX)
            target_link_libraries(check_${mod} PRIVATE m)
        endif()
        add_test(NAME ${mod}_frame COMMAND check_${mod})
    endforeach()
endif()

if(WITH_PLUTO)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SOAPY REQUIRED IMPORTED_TARGET SoapySDR>=0.8)
    target_compile_definitions(receiver PRIVATE WITH_PLUTO)
    add_executable(rx src/radio/rx.cpp)
    add_executable(timed_io src/radio/timed_io.cpp)
    add_executable(pair_sdr src/radio/pair.cpp)
    add_executable(beacon src/radio/beacon.c)
    add_executable(bpsk src/frames/bpsk.c)
    add_executable(qpsk src/frames/qpsk.c)
    foreach(program IN ITEMS receiver rx timed_io pair_sdr beacon bpsk qpsk)
        target_link_libraries(${program} PRIVATE PkgConfig::SOAPY m)
    endforeach()
endif()

if(BUILD_GUI)
    find_package(SDL2 REQUIRED)
    find_package(OpenGL REQUIRED)
    find_package(Threads REQUIRED)

    set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
    set(IMPLOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/implot")

    if(NOT EXISTS "${IMGUI_DIR}/imgui.cpp" OR NOT EXISTS "${IMPLOT_DIR}/implot.cpp")
        include(FetchContent)
        FetchContent_Declare(
            imgui
            GIT_REPOSITORY https://github.com/ocornut/imgui.git
            GIT_TAG v1.91.5
            GIT_SHALLOW TRUE
        )
        FetchContent_Declare(
            implot
            GIT_REPOSITORY https://github.com/epezent/implot.git
            GIT_TAG v0.16
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(imgui implot)
        set(IMGUI_DIR "${imgui_SOURCE_DIR}")
        set(IMPLOT_DIR "${implot_SOURCE_DIR}")
    endif()

    set(GUI_DEPS
        "${IMGUI_DIR}/imgui.cpp"
        "${IMGUI_DIR}/imgui_draw.cpp"
        "${IMGUI_DIR}/imgui_tables.cpp"
        "${IMGUI_DIR}/imgui_widgets.cpp"
        "${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp"
        "${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp"
        "${IMPLOT_DIR}/implot.cpp"
        "${IMPLOT_DIR}/implot_items.cpp"
    )

    add_executable(sdr_gui src/gui.cpp ${GUI_DEPS})
    target_include_directories(sdr_gui PRIVATE
        ${SDL2_INCLUDE_DIRS}
        "${IMGUI_DIR}"
        "${IMGUI_DIR}/backends"
        "${IMPLOT_DIR}"
    )
    target_link_libraries(sdr_gui PRIVATE
        PkgConfig::SOAPY
        ${SDL2_LIBRARIES}
        OpenGL::GL
        Threads::Threads
        m
    )
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        set_source_files_properties("${IMPLOT_DIR}/implot_items.cpp" PROPERTIES COMPILE_OPTIONS "-O0")
    endif()
endif()
