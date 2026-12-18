
//media_sd.c
#include "media.h"
#include "media_backends.h"
#include "ff.h"
#include "sdio_driver.h"

#include <string.h>

// ============================================================================
// Статические переменные бэкенда SD
// ============================================================================

static int sd_ready = 0;

static FATFS fs;
static FIL video_fil;
static FIL audio_fil;

static int video_open = 0;
static int audio_open = 0;

static uint32_t video_pos = 0;
static uint32_t audio_pos = 0;

static media_file_t media_list[MEDIA_MAX_FILES];
static int media_list_count = 0;
static int media_current_index = -1;

// ============================================================================
// Init
// ============================================================================
// Forward declaration or just define below
media_source_t media_sd_reset_and_init(void);
media_source_t media_sd_init(void)
{
    if (sd_ready)
    {
        return MEDIA_SD;
    }

    // 1. Пробуем инициализировать железо.
    // Внутри SD_Init есть проверка на отсутствие карты (таймауты CMD0/CMD8).
    // Если карты нет, он вернет ошибку и сам вызовет SD_Deinit().
    if (SD_Init() != SD_OK)
    {
        return MEDIA_NONE;
    }

    // 2. Затирание структуры FATFS нулями
    memset(&fs, 0, sizeof(FATFS));

    // 3. Монтирование файловой системы
    FRESULT fr = f_mount(&fs, "", 1);
    
    if (fr != FR_OK)
    {
        // Ошибка монтирования. Глушим железо, чтобы не держать его активным.
        SD_Deinit();
        return MEDIA_NONE;
    }

    sd_ready = 1;
    return MEDIA_SD;
}

// ============================================================================
// Scan
// ============================================================================

int media_sd_scan(media_file_t *files, int max_files)
{
    if (!sd_ready)
    {
        return 0;
    }

    media_list_count = 0;

    DIR dir;
    FILINFO fno;
    
    // Пытаемся открыть корень директории
    FRESULT fr = f_opendir(&dir, "/");

    if (fr != FR_OK)
    {
        // Карта пропала, файловая система повреждена или диск недоступен.
        // Сбрасываем флаг готовности, чтобы следующая попытка init прошла полностью.
        sd_ready = 0;
        
        // Пробуем размонтировать, чтобы освободить ресурсы FatFS внутри библиотеки.
        // Даже если вернет ошибку — это нормально, цель — очистить внутреннее состояние.
        f_unmount(""); 
        
        return 0;
    }

    while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0] != 0)
    {
        // Пропускаем скрытые и системные файлы
        if (fno.fattrib & (AM_HID | AM_SYS))
        {
            continue;
        }

        char *ext = strrchr(fno.fname, '.');

        if (ext && (strcmp(ext, ".BIN") == 0 || strcmp(ext, ".bin") == 0))
        {
            if (media_list_count < MEDIA_MAX_FILES)
            {
                const char *disp = fno.fname;
                strncpy(media_list[media_list_count].name, disp, 15);
                media_list[media_list_count].name[15] = '\0';
                media_list[media_list_count].size = fno.fsize;
                media_list_count++;
            }
        }
    }

    f_closedir(&dir);

    // Копируем результаты в внешний буфер, если он предоставлен
    if (files != 0 && max_files > 0)
    {
        int copy_count = media_list_count;

        if (copy_count > max_files)
        {
            copy_count = max_files;
        }

        memcpy(files, media_list, copy_count * sizeof(media_file_t));
    }

    return media_list_count;
}

// ============================================================================
// Open / close
// ============================================================================

int media_sd_open(int index)
{
    if (!sd_ready)
    {
        return -1;
    }

    if (index < 0 || index >= media_list_count)
    {
        return -1;
    }

    // Закрываем предыдущие файлы, если они были открыты
    media_sd_close();

    // Открываем файл для видео
    if (f_open(&video_fil, media_list[index].name, FA_READ) != FR_OK)
    {
        return -1;
    }

    video_open = 1;
    video_pos = 0;

    // Открываем тот же файл для аудио (отдельный дескриптор позволяет независимое чтение)
    if (f_open(&audio_fil, media_list[index].name, FA_READ) != FR_OK)
    {
        f_close(&video_fil);
        video_open = 0;
        video_pos = 0;
        return -1;
    }

    audio_open = 1;
    audio_pos = 0;
    media_current_index = index;

    return 0;
}

void media_sd_close(void)
{
    if (video_open)
    {
        f_close(&video_fil);
        video_open = 0;
    }

    if (audio_open)
    {
        f_close(&audio_fil);
        audio_open = 0;
    }

    video_pos = 0;
    audio_pos = 0;
    media_current_index = -1;
}

// ============================================================================
// Video read
// ============================================================================

int media_sd_read_at(uint32_t offset, void *buf, uint32_t len)
{
    if (!video_open)
    {
        return -1;
    }

    UINT br = 0;

    // Оптимизация: если позиция совпадает, не делаем seek
    if (offset != video_pos)
    {
        if (f_lseek(&video_fil, offset) != FR_OK)
        {
            return -1;
        }

        video_pos = offset;
    }

    if (len == 0)
    {
        return 0;
    }

    if (f_read(&video_fil, buf, len, &br) != FR_OK)
    {
        return -1;
    }

    video_pos += br;

    return (int)br;
}

// ============================================================================
// Audio read
// ============================================================================

int media_sd_audio_seek(uint32_t offset)
{
    if (!audio_open)
    {
        return -1;
    }

    if (f_lseek(&audio_fil, offset) != FR_OK)
    {
        return -1;
    }

    audio_pos = offset;

    return 0;
}

int media_sd_audio_read(void *buf, uint32_t len)
{
    if (!audio_open)
    {
        return -1;
    }

    UINT br = 0;

    if (len == 0)
    {
        return 0;
    }

    if (f_read(&audio_fil, buf, len, &br) != FR_OK)
    {
        return -1;
    }

    audio_pos += br;

    return (int)br;
}

// ============================================================================
// Filename helper
// ============================================================================

const char* media_sd_get_filename(void)
{
    if (media_current_index >= 0 && media_current_index < media_list_count)
    {
        return media_list[media_current_index].name;
    }

    return "";
}
// ============================================================================
// Hard Reset and Re-init for Manual Scan
// ============================================================================

media_source_t media_sd_reset_and_init(void)
{
    // 1. Жесткий сброс железа
    SD_Deinit(); 
    
    // Пауза для стабилизации контактов
    for(volatile int i=0; i<50000; i++) __NOP(); 

    // 2. Сброс программного состояния
    sd_ready = 0;
    
    // 3. Попытка инициализации
    if (SD_Init() != SD_OK)
    {
        return MEDIA_NONE;
    }

    // 4. Чистая структура FatFS
    memset(&fs, 0, sizeof(FATFS));

    // 5. Монтирование
    FRESULT fr = f_mount(&fs, "", 1);
    
    if (fr != FR_OK)
    {
        SD_Deinit();
        return MEDIA_NONE;
    }

    sd_ready = 1;
    
    // Важно: обновляем глобальный источник в диспетчере!
    // Но media_sd.c не знает про active_source в media.c.
    // Поэтому возвращаем успех, а caller (media.c) установит источник.
    
    return MEDIA_SD;
}