# SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
# SPDX-License-Identifier: Apache-2.0

# A library of the application: Zephyr has already fixed its own list of
# libraries by the time an application's CMakeLists.txt runs. Link it with
# target_link_libraries(app PRIVATE onie_tlvinfo).
add_library(onie_tlvinfo STATIC onie_tlvinfo.c)
target_include_directories(onie_tlvinfo PUBLIC include)
target_link_libraries(onie_tlvinfo PUBLIC zephyr_interface)
add_dependencies(onie_tlvinfo zephyr_generated_headers)
