
//diskio.c
#include "ff.h"
#include "diskio.h"
#include "sdio_driver.h"

// Функция времени для FatFS
DWORD get_fattime(void) {
    return ((DWORD)(2026 - 1980) << 25) | ((DWORD)10 << 21) | ((DWORD)22 << 16) | ((DWORD)12 << 11);
}

DSTATUS disk_initialize(BYTE pdrv) {
    // Вызываем полную инициализацию драйвера
    if (SD_Init() == SD_OK) {
        return 0; // RES_OK
    }
    return STA_NOINIT;
}

DSTATUS disk_status(BYTE pdrv) {
    // Проверяем флаг инициализации. 
    // Если SD_Init еще не вызывался успешно, статус будет NOINIT.
    // После успешного mount и работы, если карта выпадет, 
    // следующие операции чтения вернут ошибку, и FatFS сам переведет диск в ERROR.
    // Но для начала пусть всегда возвращает OK, если мы прошли init.
    // Реальная проверка наличия происходит через ошибки чтения в disk_read.
    return 0; 
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, DWORD sector, UINT count) {
    // Если счетчик равен 0, ничего делать не нужно
    if (count == 0) return RES_PARERR;

    // Читаем блоки
    // SD_ReadBlock ожидает адрес блока (для SDHC/SDXC) или байтовый адрес (для старых SD).
    // Наша реализация SD_ReadBlock в sdio_driver.c уже учитывает is_sdhc.
    
    for (UINT i = 0; i < count; i++) {
        if (SD_ReadBlock(sector + i, buff + (i * 512), 512) != SD_OK) {
            // Если чтение упало, вероятно, карта извлечена или повреждена.
            // Возвращаем ошибку, чтобы FatFS пометил диск как неисправный.
            return RES_ERROR;
        }
    }
    return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, DWORD sector, UINT count) {
    return RES_ERROR; // Только чтение
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
    DRESULT res = RES_ERROR;
    switch (cmd) {
        case CTRL_SYNC:
            res = RES_OK;
            break;
        case GET_SECTOR_COUNT:
            // Заглушка. Для чтения это не критично, если размер известен из MBR/FAT.
            *(DWORD*)buff = 1000000; 
            res = RES_OK;
            break;
        case GET_SECTOR_SIZE:
            *(WORD*)buff = 512;
            res = RES_OK;
            break;
        case GET_BLOCK_SIZE:
            *(DWORD*)buff = 1;
            res = RES_OK;
            break;
    }
    return res;
}