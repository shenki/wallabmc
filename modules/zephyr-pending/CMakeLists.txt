# SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
# SPDX-License-Identifier: Apache-2.0

zephyr_include_directories(include)

zephyr_library()
zephyr_library_sources_ifdef(CONFIG_ONIE_TLVINFO lib/utils/onie_tlvinfo.c)
zephyr_library_sources_ifdef(CONFIG_NVMEM_PROVIDER_ONIE_TLVINFO
  drivers/nvmem_provider/nvmem_provider_onie_tlvinfo.c
)
# Without a source file the library would be empty, which CMake rejects
zephyr_library_sources(${ZEPHYR_BASE}/misc/empty_file.c)
