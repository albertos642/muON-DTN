# @file CMakeLists.txt
# @brief Root CMake project definition for ESP-IDF.
#
# @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
# @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
# @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.

cmake_minimum_required(VERSION 3.16)

list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../ggg")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(muon_dtn)
