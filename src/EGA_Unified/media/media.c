
//media.c
#include "media.h"
#include "media_backends.h"

static media_source_t active_source = MEDIA_NONE;

// ============================================================================
// Init
// ============================================================================

media_source_t media_init(void)
{
    if (active_source != MEDIA_NONE)
    {
        return active_source;
    }

    active_source = media_sd_init();

    if (active_source != MEDIA_NONE)
    {
        return active_source;
    }

    active_source = media_flash_init();

    return active_source;
}

// ============================================================================
// Scan
// ============================================================================

int media_scan(media_file_t *files, int max_files)
{
    if (active_source == MEDIA_SD)
    {
        return media_sd_scan(files, max_files);
    }

    if (active_source == MEDIA_FLASH)
    {
        return media_flash_scan(files, max_files);
    }

    return 0;
}

// ============================================================================
// Open / close
// ============================================================================

int media_open(int index)
{
    if (active_source == MEDIA_SD)
    {
        return media_sd_open(index);
    }

    if (active_source == MEDIA_FLASH)
    {
        return media_flash_open(index);
    }

    return -1;
}

void media_close(void)
{
    if (active_source == MEDIA_SD)
    {
        media_sd_close();
        return;
    }

    if (active_source == MEDIA_FLASH)
    {
        media_flash_close();
        return;
    }
}

// ============================================================================
// Video read
// ============================================================================

int media_read_at(uint32_t offset, void *buf, uint32_t len)
{
    if (active_source == MEDIA_SD)
    {
        return media_sd_read_at(offset, buf, len);
    }

    if (active_source == MEDIA_FLASH)
    {
        return media_flash_read_at(offset, buf, len);
    }

    return -1;
}

// ============================================================================
// Audio read
// ============================================================================

int media_audio_seek(uint32_t offset)
{
    if (active_source == MEDIA_SD)
    {
        return media_sd_audio_seek(offset);
    }

    if (active_source == MEDIA_FLASH)
    {
        return media_flash_audio_seek(offset);
    }

    return -1;
}

int media_audio_read(void *buf, uint32_t len)
{
    if (active_source == MEDIA_SD)
    {
        return media_sd_audio_read(buf, len);
    }

    if (active_source == MEDIA_FLASH)
    {
        return media_flash_audio_read(buf, len);
    }

    return -1;
}

// ============================================================================
// Info
// ============================================================================

media_source_t media_get_source(void)
{
    return active_source;
}

const char* media_get_filename(void)
{
    if (active_source == MEDIA_SD)
    {
        return media_sd_get_filename();
    }

    if (active_source == MEDIA_FLASH)
    {
        return media_flash_get_filename();
    }

    return "";
}
// ============================================================================
// Try to reconnect SD if current source is Flash
// ============================================================================

media_source_t media_try_sd_reconnect(void)
{
    if (active_source != MEDIA_FLASH)
    {
        return active_source;
    }

    // 1. Пробуем инициализировать железо
    media_source_t s = media_sd_init();

    if (s != MEDIA_SD)
    {
        return active_source;
    }

    // 2. Пробуем просканировать файлы
    media_file_t tmp[MEDIA_MAX_FILES];
    int count = media_sd_scan(tmp, MEDIA_MAX_FILES);

    if (count <= 0)
    {
        // Сканирование не нашло файлов.
        // Возможные причины:
        // а) Карта пуста или без .BIN
        // б) Карта была вытащена, и scan обнулил sd_ready
        // в) Ошибка чтения ФС
        
        // Если sd_ready стал 0 (что делает scan при ошибке opendir),
        // значит следующая попытка init будет полной.
        // Мы остаемся на Flash.
        return active_source;
    }

    // 3. Все хорошо, переключаемся
    active_source = MEDIA_SD;
    return active_source;
}

// ============================================================================
// Force switch to Flash backend (e.g., if SD failed or removed)
// ============================================================================

void media_switch_to_flash(void)
{
    // Закрываем текущий источник, чтобы освободить ресурсы
    if (active_source == MEDIA_SD)
    {
        media_sd_close();
        // Сбрасываем флаг готовности SD, чтобы следующая попытка была полной
        // Но так как sd_ready статичная переменная внутри media_sd.c, 
        // нам нужен способ её сбросить. 
        // Проще всего: вызовем deinit через новый интерфейс или просто оставим active_source = FLASH
        
        // Для надежности можно добавить extern void SD_Deinit() сюда, 
        // но сейчас достаточно просто сменить источник.
        // Однако, чтобы избежать конфликтов FIL структур, лучше явно закрыть файл.
    }
    
    // Инициализируем Flash, если он еще не готов
    if (active_source != MEDIA_FLASH)
    {
        media_source_t s = media_flash_init();
        
        if (s == MEDIA_FLASH)
        {
            active_source = MEDIA_FLASH;
        }
        else
        {
            // Если даже Flash не поднялся, ставим NONE, чтобы не было ложных надежд
            active_source = MEDIA_NONE;
        }
    }
}
// ============================================================================
// Force re-initialization of SD backend regardless of current state
// Used by manual "RESCAN" feature in Flash menu
// ============================================================================


media_source_t media_force_sd_reinit(void)
{
    // Закрываем текущие ресурсы
    if (active_source == MEDIA_SD) media_sd_close();
    if (active_source == MEDIA_FLASH) media_flash_close();

    // Пробуем поднять SD
    media_source_t result = media_sd_reset_and_init();

    if (result == MEDIA_SD)
    {
        // Успех! Меняем активный источник
        active_source = MEDIA_SD;
        return MEDIA_SD;
    }
    else
    {
        // Неудача. Возвращаемся на Flash (если он был доступен ранее)
        // Или пытаемся поднять Flash заново, если он тоже упал
        if (media_flash_init() == MEDIA_FLASH)
        {
            active_source = MEDIA_FLASH;
        }
        else
        {
            active_source = MEDIA_NONE;
        }
        return MEDIA_NONE;
    }
}
