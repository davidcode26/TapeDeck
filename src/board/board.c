/* Shared by all boards. */
#include "board/board.h"
#include "esp_vfs_fat.h"

bool board_sd_space(uint64_t *total, uint64_t *free_bytes)
{
    /* not statvfs(): ESP-IDF's is a stub that always fails */
    return esp_vfs_fat_info(BOARD_SD_ROOT, total, free_bytes) == ESP_OK;
}
