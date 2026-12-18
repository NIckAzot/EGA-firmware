# Сторонние компоненты и их лицензии

Лицензия проекта (MIT, файл LICENSE) распространяется ТОЛЬКО на собственный
код этого проекта. Перечисленные ниже компоненты остаются под своими
лицензиями. Ничто здесь их не перелицензирует.

| Компонент | Лицензия | Распространяется с проектом |
|:--|:--|:--|
| OpenOCD (xPack) | GPL-2.0-or-later | да, папкой openocd |
| FatFs (ChaN) | BSD-style | да, в исходниках |
| STM32 USB Device Library | ST Universal Software License | да, в исходниках |
| STM32 HAL / CMSIS | ST Universal Software License | нет, берётся из PlatformIO |
| FFmpeg (отдельный exe) | LGPL v2.1+ / GPL v2+ | НЕТ, пользователь скачивает сам |
| FFmpeg внутри OpenCV | LGPL v2.1 | да, DLL в составе opencv-python |
| Python | PSF License v2 | нет |
| OpenCV | Apache 2.0 / BSD-3 | нет, устанавливается pip |
| NumPy | BSD-3 | нет, устанавливается pip |
| PySerial | BSD-3 | нет, устанавливается pip |
| PyInstaller | GPL-2.0 с исключением на бандлинг | нет, инструмент сборки |

---

## OpenOCD

Программатор SWD. Заменяет STM32CubeProgrammer, который ранее использовался
в проекте: CubeProgrammer  проприетарное ПО ST с ограничением только для
устройств ST и запретом вовлечения в copyleft, поэтому он больше не
распространяется с этим проектом и не требуется для работы.

    версия дистрибутива   xPack OpenOCD 0.12.0-1
    версия OpenOCD        0.12.0
    лицензия              GPL-2.0-or-later
    upstream              https://github.com/openocd-org/openocd.git
    upstream tag          v0.12.0
    дистрибутив           https://github.com/xpack-dev-tools/openocd-xpack
    релизы                https://xpack.github.io/openocd/releases/

Что входит в поставку, в папке openocd:

    bin/                  openocd.exe и DLL
    scripts/              конфигурации interface/ и target/
    distro-info/licenses/ текст GPL для OpenOCD и лицензии всех встроенных
                          зависимостей: libusb, libftdi, libiconv, hidapi,
                          autoconf, automake, libtool, pkg-config, texinfo
    distro-info/scripts/  сборочные скрипты xPack под MIT, документирующие
                          применённые патчи и точную ревизию upstream

Текст GPL для OpenOCD лежит в
openocd/distro-info/licenses/openocd-0.12.0/COPYING и распространяется
вместе с бинарником, как требует лицензия.

Соответствующий исходник: upstream-тег v0.12.0 плюс сборочные скрипты и
патчи xPack, включённые в distro-info/scripts. Суффикс "-dirty" в строке
версии означает локально применённые патчи дистрибутива; они входят в
поставку в виде этих скриптов.

OpenOCD вызывается как отдельный процесс. Собственный код проекта от него
не производен и остаётся под MIT.

---

## FatFs

Файловая система SD-карты. Автор ChaN. Исходники в src/EGA_Unified/fatfs/,
лицензия приведена в шапке ff.c дословно:

    /*----------------------------------------------------------------------------/
    /  FatFs - Generic FAT Filesystem Module  R0.16                               /
    /-----------------------------------------------------------------------------/
    /
    / Copyright (C) 2025, ChaN, all right reserved.
    /
    / FatFs module is an open source software. Redistribution and use of FatFs in
    / source and binary forms, with or without modification, are permitted provided
    / that the following condition is met:
    /
    / 1. Redistributions of source code must retain the above copyright notice,
    /    this condition and the following disclaimer.
    /
    / This software is provided by the copyright holder and contributors "AS IS"
    / and any warranties related to this software are DISCLAIMED.
    / The copyright owner or contributors be NOT LIABLE for any damages caused
    / by use of this software.
    /
    /----------------------------------------------------------------------------*/

http://elm-chan.org/fsw/ff/00index_e.html

---

## STM32 USB Device Library

Стек USB CDC. Исходники в src/USB_Monitor/usb_lib/. Шапка usbd_core.c:

    Copyright (c) 2015 STMicroelectronics.
    All rights reserved.

    This software is licensed under terms that can be found in the LICENSE file
    in the root directory of this software component.
    If no LICENSE file comes with this software, it is provided AS-IS.

Файл LICENSE компонента лежит рядом с исходниками, если он поставлялся
в составе пакета; иначе применяется формулировка AS-IS из шапки.

---

## STM32 HAL / CMSIS

Драйверы и заголовки CMSIS. STMicroelectronics, ST Universal Software License.
В репозиторий не входят: берутся из пакета framework-stm32cubef4 при сборке
через PlatformIO.

---

## FFmpeg внутри OpenCV

Пакет opencv-python включает opencv_videoio_ffmpeg500_64.dll  сборку
FFmpeg 5.0 под LGPL v2.1. Она попадает в исполняемый файл вместе с OpenCV
и является динамически подключаемой: пользователь может заменить её своей
сборкой, чем и выполняется требование LGPL о возможности перелинковки.

    текст LGPL v2.1   https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html
    исходники FFmpeg  https://ffmpeg.org/download.html (ветка 5.0)
    сборка OpenCV     https://github.com/opencv/opencv-python

Проект FFmpeg не модифицирует.

---

## FFmpeg как отдельный инструмент

НЕ распространяется с этим проектом. Пользователь скачивает его сам,
см. docs/FFMPEG_SETUP.md. Инструмент вызывает ffmpeg.exe как отдельный процесс.

FFmpeg распространяется под LGPL v2.1 или новее; сборки, включающие
GPL-компоненты (в частности libx264), подчиняются GPL v2 или новее.
Тексты лицензий и исходники: https://ffmpeg.org/

---

## Инструменты Python

    Python      PSF License v2   https://docs.python.org/3/license.html
    OpenCV      Apache 2.0 / BSD-3   https://opencv.org/license/
    NumPy       BSD-3            https://numpy.org/license/
    PySerial    BSD-3            https://github.com/pyserial/pyserial/blob/master/LICENSE
    PyInstaller GPL-2.0 с исключением на бандлинг, плюс Apache 2.0 для части файлов
                https://pyinstaller.org/en/stable/license.html
    PlatformIO  Apache 2.0       https://github.com/platformio

Эти компоненты не входят в поставку; они устанавливаются пользователем
при сборке из исходников. Исключение  PyInstaller: его исключение прямо
разрешает распространять собранные приложения под лицензией автора
приложения.
