cmake_minimum_required(VERSION 4.2)
project(
    UASDSubjectsSearcher
    VERSION 0.1.0
    LANGUAGES CXX
    DESCRIPTION "Software para buscar asignaturas de la UASD, a partir de la programación docente."
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Concurrent Core Widgets)
find_package(OpenMP REQUIRED)
find_package(OpenXLSX CONFIG REQUIRED)

qt_standard_project_setup()

qt_add_executable(UASDSubjectsSearcher
    WIN32 MACOSX_BUNDLE
    config.hpp.in
    main.cpp
    mainwindow.cpp
    mainwindow.hpp
    mainwindow.ui
    subject.hpp
    workerprogress.hpp
    dataexporter.hpp dataexporter.cpp
)

configure_file(config.hpp.in config.hpp)

target_link_libraries(UASDSubjectsSearcher
    PRIVATE
    OpenMP::OpenMP_CXX
    OpenXLSX::OpenXLSX
    Qt::Concurrent
    Qt::Core
    Qt::Widgets
)

install(TARGETS UASDSubjectsSearcher
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

qt_generate_deploy_app_script(
    TARGET UASDSubjectsSearcher
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})
