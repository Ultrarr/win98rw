# Кириллица и русский интерфейс

Как win98rw работает с языками: кодовые страницы, локали, шрифты,
раскладка клавиатуры и переводы программ.

## Кодовые страницы и локаль

`w32/kernel32/nls.c`. Таблицы делает `tools/mkcp.py` при сборке (из
открытых таблиц Unicode, которые есть в Python).

- ANSI: 1250, 1251, 1252; OEM: 437, 850, 866; UTF-8 (65001).
- `MultiByteToWideChar`, `WideCharToMultiByte` (с заменой похожим
  символом: «» в ", — в -; флаги `MB_USEGLYPHCHARS`, `WC_NO_BEST_FIT_CHARS`),
  `GetCPInfo`, `IsValidCodePage`.
- Системные кодовые страницы и локаль берутся там же, где их держит
  Windows 98:

  ```
  [HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\Nls\CodePage]
  "ACP"="1251"
  "OEMCP"="866"

  [HKEY_CURRENT_USER\Control Panel\International]
  "Locale"="00000419"
  ```

  Без этих ключей система американская (1252/437, 0409h). Тестовый реестр
  (`tests/registry/base.reg`) русский.
- Локали 0409h и 0419h: `GetLocaleInfoA`, `GetDateFormatA` (родительный
  падеж месяца после числа: «30 ноября 2026 г.»), `GetTimeFormatA`,
  `CompareStringA/W` (Ё после Е), `LCMapStringA/W`, `GetStringTypeA/W`,
  `lstrcmpiA/W`, `GetUserDefaultLangID` и соседи.
- `FindResource` выбирает ресурс на языке пользователя, затем того же
  основного языка, нейтральный, английский.
- USER32: `CharUpper`, `CharLower`, `IsCharAlpha` по таблицам кодовой
  страницы ANSI (`W98RW_NlsTables` из KERNEL32), `CharToOem`/`OemToChar`
  переводят 1251 ↔ 866.

## Шрифты

`w32/gdi32/font.c`. GDI32 читает растровые шрифты Windows: файлы `.FON`
(NE-модуль с ресурсами FONT в формате Windows 3.0, версии 2.0 и 3.0;
формат описан в Windows SDK).

- При старте грузятся файлы из SYSTEM.INI `[boot]` `fonts.fon`,
  `fixedfon.fon`, `oemfonts.fon`; если их нет, то наши
  `SYS<ANSI>.FON` и `OEM<OEM>.FON` (например `SYS1251.FON`, `OEM866.FON`),
  при их отсутствии 1252/437, затем 1251/866. На дискете 1,44 МБ
  (`interactive.img`, реестр русский) лежат только 1251 и 866: места мало.
  Имя без пути ищется рядом с GDI32.DLL, в каталоге Windows, в его `FONTS`
  и в системном каталоге. `AddFontResourceA` добавляет файлы.
- Подбор шрифта в `CreateFont`: набор символов (OEM или нет), имя (и
  обычные имена Windows: System, Fixedsys, Courier, Terminal, Small Fonts),
  высота (положительная или отрицательная, как в Windows), насыщенность,
  шаг. Жирный дорисовывается из обычного, если жирного нет. Ширины
  символов свои у каждого (пропорциональные шрифты тоже работают).
- Если файлов нет совсем, остаются шрифты BIOS 8x16 и 8x8, как раньше.
- `ExtTextOutW`, `TextOutW`, `GetTextExtentPoint32W` есть (через ANSI,
  как в Windows 98).

Наши шрифты собирает `tools/mkfon.py` из **Terminus Font**
(`fonts/*.bdf`, лицензия SIL OFL 1.1, см. [../fonts/README.md](../fonts/README.md)):

| Начертание | Размер | Где используется |
|---|---|---|
| W98RW System | 8x16, жирный | `SYSTEM_FONT`: заголовки, кнопки, меню |
| W98RW Fixed | 8x16 | `ANSI_FIXED_FONT`, высота 13 и больше |
| W98RW Small | 6x12 | `DEFAULT_GUI_FONT` (высота -11): оболочка, FM |
| W98RW Terminal | 8x16 и 6x12, OEM | `OEM_FIXED_FONT`: окно DOS |

Шрифты Microsoft мы не берём (clean-room, [CLEANROOM.md](CLEANROOM.md)).
Пользователь может положить свои `.FON` из своей копии Windows и указать
их в SYSTEM.INI.

## Раскладка клавиатуры

`w32/user32/kbd.c`. Клавиши приходят от BIOS (там только US); при
активной русской раскладке символы клавиш берутся из таблицы ЙЦУКЕН
(кодовая страница 1251), виртуальные коды остаются прежними, как в
Windows.

- Раскладки и клавиши переключения там же, где у Windows 98:

  ```
  [HKEY_CURRENT_USER\Keyboard Layout\Preload]
  "1"="00000409"
  "2"="00000419"

  [HKEY_CURRENT_USER\Keyboard Layout\Toggle]
  "Hotkey"="1"        ; 1 Alt+Shift, 2 Ctrl+Shift, 3 нет
  ```

  Без них: английская, и русская, если кодовая страница ANSI 1251.
- Переключение срабатывает, когда отпущены клавиши сочетания и между
  ними ничего не нажималось. Раскладка одна на все программы. Окно с
  фокусом получает `WM_INPUTLANGCHANGE`, оболочка `HSHELL_LANGUAGE`.
- `GetKeyboardLayout`, `GetKeyboardLayoutList`, `ActivateKeyboardLayout`
  (в том числе `HKL_NEXT`/`HKL_PREV`), `LoadKeyboardLayoutA`,
  `GetKeyboardLayoutNameA`; `VkKeyScanA` знает русские буквы; Alt+буква
  даёт букву активной раскладки (для мнемоник «&Файл»).
- SHELL показывает En/Ru возле часов, щелчок переключает.

## Слова самого USER32

`w32/user32/lang.c`: кнопки MessageBox (ОК, Отмена, Да, Нет, Прервать,
Повторить, Пропустить), заголовок «Ошибка», системное меню окна
(Восстановить, Переместить, Размер, Свернуть, Развернуть, Закрыть) на
языке пользователя или на том, что передан в `MessageBoxExA`.

## Имена файлов

Программы видят имена файлов в кодовой странице ANSI (1251), а на диске
DOS они лежат в OEM (866), как в Windows 98. KERNEL32 переводит имена в
обе стороны: при открытии, создании, поиске (`FindFirstFileA`), в
`GetCurrentDirectoryA` и `GetFullPathNameA`. Символ, которого нет в OEM,
становится «_». `SetFileApisToOEM` переключает процесс на OEM-имена,
`AreFileApisANSI` сообщает, что выбрано.

У FreeDOS своя таблица заглавных букв (cp437), поэтому строчные русские
буквы в именах пока могут испортиться; надёжнее заглавные. Исправит
`COUNTRY=007,866` в FreeDOS.

## Программы на двух языках

Строки, меню и диалоги лежат в ресурсах дважды: `LANGUAGE 0x09, 0x01`
и `LANGUAGE 0x19, 0x01` (файлы `.rc` в UTF-8 с
`#pragma code_page(65001)`, windres переводит их в Unicode), а
`FindResource` выбирает язык пользователя. USER32 переводит текст меню и
диалогов из шаблона в кодовую страницу ANSI.

- SHELL (`shell/shell.rc`): кнопка «Пуск», окно «Выполнить», вопрос о
  выходе. Пункты меню «Пуск» берутся из `SHELL.INI`: секция
  `[Name.LLLL]` (`[Programs.0419]`) заменяет `[Name]` для пользователя
  этого языка. Файл в кодировке 1251.
- FM (`apps/fm/fm.rc`): меню, колонки, вопросы, справка; даты файлов
  в формате локали.
- Окно MS-DOS (`apps/dosprmpt/dosprmpt.rc`): заголовок и меню.
- CONTROL (`tools/control/control.rc`): все страницы. Командная строка
  остаётся английской (`CONTROL display|sound|mouse|drivers|language`).
- REGEDIT (`w32/regedit/regedit.rc`): меню, диалоги, «(по умолчанию)».
  Командная строка и сообщения в текстовом режиме английские.

## Выбор языка

Страница «Язык и раскладка» в панели управления (`CONTROL language`):

- язык интерфейса: английский или русский (`Locale` = 00000409 или
  00000419);
- переключение раскладок: Alt+Shift, Ctrl+Shift или нет (`Toggle\Hotkey`);
- установлена ли русская раскладка (список `Preload`).

Если выбран русский, а кодовая страница ANSI не 1251, страница ставит
ACP=1251 и OEMCP=866, иначе кириллица была бы «?». Настройки действуют
для программ, запущенных после изменения. Логика в
`tools/control/settings.c`, тесты в `tests/host/cfgtest.c`.

## Проверка

`NLSTEST.EXE` (`tests/nlstest.c`, в CI `W32RUN NLSTEST /T`): кодовые
страницы туда и обратно, UTF-8, замена символов, локаль, даты, сравнение
строк, регистр и раскладки в USER32, ресурсы на двух языках, шрифты и отрисовка
кириллической буквы.

## Дальше

- DOS: шрифт 866 для полноэкранного текстового режима и драйвер
  клавиатуры для DOS-машин (FreeDOS DISPLAY и KEYB).
- FreeDOS `COUNTRY=007,866`: верные заглавные буквы 866 в именах файлов.
- Сообщения DRVINST (ошибки установки драйвера) пока английские.
