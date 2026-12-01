# Документация

Новые документы пишутся по-русски, термины можно по-английски. Часть
старых и технических документов (DirectX, спецификации clean-room) на
английском.

## С чего начать

| Документ | Для чего |
|---|---|
| [../README.md](../README.md) | что это за проект, что уже работает, как собрать |
| [PLAN.md](PLAN.md) | этапы, что сделано, что сейчас в работе, что дальше, известные проблемы, принятые решения |
| [STRUCTURE.md](STRUCTURE.md) | устройство кода: загрузка, адресное пространство, каталоги и модули, сборка, тесты, CI |
| [TESTING.md](TESTING.md) | ручная проверка: дискеты, 86Box, настоящее железо, коды ошибок тестов |

## Правила

| Документ | Для чего |
|---|---|
| [CLEANROOM.md](CLEANROOM.md) | что можно и чего нельзя брать из Windows; что делать с «загрязнённым» кодом (англ.) |
| [cleanroom/](cleanroom/) | спецификации словами для clean-room реализаций (англ.): по ним пишется код, менять их только вместе с кодом |

Спецификации clean-room:

| Файл | По нему написано |
|---|---|
| [cleanroom/vxd-services.md](cleanroom/vxd-services.md) | VXDLDR, V86MMGR, семафоры, перехват портов, владение IRQ, EBDA (`kernel/vxdldr.c`, `v86mmgr.c`, части `vmm.c`, `vpicd.c`, `vm.c`) |
| [cleanroom/win16-display.md](cleanroom/win16-display.md) | Win16-хост для драйверов дисплея: NE, переходы 32↔16, KERNEL, DIBENG (`w16/`) |
| [cleanroom/vdd.md](cleanroom/vdd.md) | VDD, mini-VDD, VFLATD (`kernel/vdd.c`) |

## Железо и замеры

| Документ | Для чего |
|---|---|
| [HARDWARE.md](HARDWARE.md) | проверочные ноутбуки, их чипы и ряды (основной, дополнительный) |
| [BENCH.md](BENCH.md) | скорость и память против Windows 98 на каждом прогоне CI: метод, метрики, результаты |
| [BASELINE.md](BASELINE.md) | эталонные замеры Windows 98 SE: память, время загрузки; цели для win98rw (англ.) |
| [../86box/README.md](../86box/README.md) | профили 86Box для ноутбуков и чем они отличаются от настоящих |

## DirectX и драйверы

Справочник и план стадий DX-0…DX-10 (англ.):

| Документ | Для чего |
|---|---|
| [directx/README.md](directx/README.md) | обзор и правила clean-room для DirectX |
| [directx/components.md](directx/components.md) | все компоненты DirectX 1.0–9.0c: интерфейсы, файлы, ключи реестра |
| [directx/driver-model.md](directx/driver-model.md) | HAL и HEL, интерфейсы драйверов Windows 9x |
| [directx/hardware.md](directx/hardware.md) | видео- и звуковые чипы ноутбуков: что умеют, какой уровень DirectX |
| [directx/plan.md](directx/plan.md) | план по стадиям, порядок, что берём из Wine |
| [directx/ddraw.md](directx/ddraw.md) | наш DDRAW.DLL (DX-2): слои, интерфейс драйвера, режимы, память, блиттеры (англ.) |
| [directx/d3d.md](directx/d3d.md) | наш D3DIM.DLL (DX-6): Direct3D 3–7, DrawPrimitives2, геометрия, программный растеризатор |

## Программы

| Документ | Для чего |
|---|---|
| [../apps/fm/README.md](../apps/fm/README.md) | файловый менеджер FM: клавиши, FM.INI (англ.) |

## Как вести документацию

- Сделал заметную часть — отметь в [PLAN.md](PLAN.md) (с номером PR) и,
  если появились новые каталоги, модули или тесты, в
  [STRUCTURE.md](STRUCTURE.md).
- Подробный план отдельного направления живёт в своём документе
  (как `directx/plan.md`), а в `PLAN.md` — только краткий статус и ссылка.
- Новый способ ручной проверки — в [TESTING.md](TESTING.md).
- Спецификации в `cleanroom/` пишет тот, кто не видел реализацию, и
  только из разрешённых источников ([CLEANROOM.md](CLEANROOM.md)).
