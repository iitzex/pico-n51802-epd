/* nRF51802 + S130 v2.0.1 memory layout.
 *
 * S130 2.0.1 reserves code region 0 from 0x00000000 to 0x0001AFFF and,
 * for one peripheral link with one vendor UUID and the default bandwidth
 * (APP_RAM_BASE_CENTRAL_LINKS_0_PERIPH_LINKS_1_... = 0x20001FE8 per the
 * SDK's app_ram_base.h), the bottom 0x1FE8 bytes of RAM.
 *
 * That leaves 0x2000 (8 KiB) of RAM for the application, which is what this
 * board has spare on top of its 16 KiB total. The default
 * armgcc_s130_nrf51822_xxaa.ld shipped with the SDK uses 0x200013C8, which is
 * not enough for a peripheral link; sd_ble_enable() would then return
 * NRF_ERROR_NO_MEM.
 */

SEARCH_DIR(.)
GROUP(-lgcc -lc -lnosys)

MEMORY
{
  FLASH (rx) : ORIGIN = 0x0001b000, LENGTH = 0x00025000
  RAM (rwx)  : ORIGIN = 0x20001fe8, LENGTH = 0x00002018
}

SECTIONS
{
  .fs_data :
  {
    PROVIDE(__start_fs_data = .);
    KEEP(*(.fs_data))
    PROVIDE(__stop_fs_data = .);
  } > RAM
  .pwr_mgmt_data :
  {
    PROVIDE(__start_pwr_mgmt_data = .);
    KEEP(*(.pwr_mgmt_data))
    PROVIDE(__stop_pwr_mgmt_data = .);
  } > RAM
} INSERT AFTER .data;

INCLUDE "nrf5x_common.ld"
