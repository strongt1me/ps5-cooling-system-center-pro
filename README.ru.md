<div align="center">

<img src="docs/images/header.jpg" alt="PS5 Cooling &amp; System Center - Pro" width="860">

# PS5 Cooling & System Center - Pro

**Управление вентилятором, контроль температуры и системный центр для PlayStation 5 с джейлбрейком,<br>в браузере (консоль, телефон, ПК) или как полноэкранное приложение на телевизоре с геймпадом, на семи языках.**

![Версия](https://img.shields.io/badge/%D0%92%D0%B5%D1%80%D1%81%D0%B8%D1%8F-2.12.0-1f6feb)
![Прошивка](https://img.shields.io/badge/FW-1.00%E2%80%9314.22%20%D0%BF%D0%BE%D0%B4%D0%B4%D0%B5%D1%80%D0%B6%D0%BA%D0%B0-2ea44f)
![Лицензия](https://img.shields.io/badge/%D0%9B%D0%B8%D1%86%D0%B5%D0%BD%D0%B7%D0%B8%D1%8F-GPL--3.0--or--later-blue)
![Платформа](https://img.shields.io/badge/%D0%9F%D0%BB%D0%B0%D1%82%D1%84%D0%BE%D1%80%D0%BC%D0%B0-PS5%20Payload-003791)
![Языки](https://img.shields.io/badge/%D0%AF%D0%B7%D1%8B%D0%BA%D0%B8-DE%20%C2%B7%20EN%20%C2%B7%20IT%20%C2%B7%20ES%20%C2%B7%20FR%20%C2%B7%20RU%20%C2%B7%20SV-lightgrey)

[Функции](#функции) · [Быстрый старт](#быстрый-старт) · [Требования](#требования) · [Использование](#использование) · [Документация](#документация) · [Правовая информация](#правовая-информация-и-отказ-от-ответственности) · [Благодарности](#авторы-и-благодарности)

[Deutsch](README.de.md) · [English](README.md) · [Italiano](README.it.md) · [Español](README.es.md) · [Français](README.fr.md) · **Русский** · [Svenska](README.sv.md)

<img src="docs/images/en/kuehlung.jpg" alt="Охлаждение: температура, вентилятор, запущенная игра, целевая температура и режим" width="860">

</div>

Homebrew-пейлоад (ELF), который читает датчики температуры PS5, управляет вентилятором по тихой настраиваемой кривой комфорта и содержит браузерное приложение и полноэкранное приложение. Кроме того: управление играми, файлами, пейлоадами и профилем. Всё работает на самой консоли, без ПК и без интернета.

## Два интерфейса

Одно приложение, два способа управления. Полноэкранное приложение умеет почти всё, что и браузерное; только загрузка файлов на консоль и с консоли работает исключительно в браузере.

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung.jpg" alt="Браузерное приложение: охлаждение"></td>
    <td width="50%"><img src="docs/images/en/vollbild-kuehlung.jpg" alt="Полноэкранное приложение: охлаждение"></td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🌐 Браузерное приложение</h3>
      В браузере консоли или с телефона и ПК в домашней сети: <code>http://&lt;PS5-IP&gt;:8086</code>. Плитка <b>FAKE86922</b> по нажатию открывает браузер консоли с приложением. Четыре темы, семь языков, руководство и FAQ встроены.
    </td>
    <td valign="top">
      <h3>📺 Полноэкранное приложение</h3>
      Плитка <b>FAKE86921</b> в медиа-разделе консоли занимает весь экран телевизора и управляется только геймпадом, без браузера. L1/R1 переключают страницу, L2/R2 — вид, <b>X</b> открывает или запускает, <b>Треугольник</b> показывает больше, <b>Квадрат</b> открывает действия.
    </td>
  </tr>
</table>

## Функции

<table>
  <tr>
    <td width="33%" valign="top">
      <h3>🌡️ Охлаждение</h3>
      Тихая регулировка вентилятора на целевую температуру (50–91 °C), режимы, профили для игр (с предложениями по вашим сеансам и измеренным эффектом), ночной режим с более тихой целью, самотест вентилятора, аварийный разгон и сторож вентилятора.
    </td>
    <td width="33%" valign="top">
      <h3>📊 Показания</h3>
      Процессор, основной чип, GPU (Pro), вентилятор, нагрузка ядер, частоты, линии питания, FPS и батарея геймпада, с историей.
    </td>
    <td width="33%" valign="top">
      <h3>🎮 Игры</h3>
      Запуск, закрытие, копирование, перенос, удаление, конвертация в exFAT/ffpkg/ffpfsc/FPKG, пакеты LZ4 и zstd, APR-EMU, PlayGo. Вид: компактный (по умолчанию) или крупный.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>💾 Игры без установки</h3>
      Fake PKG для PS4 с USB-накопителя с обновлениями и DLC (PS4Mount), FPKG для PS5, папки игр и образы (Kraken Mount); оба встроены.
    </td>
    <td valign="top">
      <h3>📦 Пакеты и сохранения</h3>
      Поиск, разделение и установка PKG; резервное копирование и восстановление сохранений и перенос их на другую консоль в виде ZIP; время игры с температурами.
    </td>
    <td valign="top">
      <h3>📁 Файлы и пейлоады</h3>
      Файловый менеджер для консоли и накопителей (и NTFS) с поиском; загрузка пейлоадов из двух списков (один из них — список Payload Manager), запуск и остановка, загрузка подряд как профиль.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🖥️ Система и журнал</h3>
      Модель, прошивка, сеть, экран; журнал событий и журнал ядра в реальном времени с записью.
    </td>
    <td valign="top">
      <h3>🕹️ Кнопки геймпада</h3>
      L1/R1 переключают страницы, L2/R2 прокручивают; двойное нажатие Mute показывает температуру и вентилятор на ТВ.
    </td>
    <td valign="top">
      <h3>🚀 Плитки запуска</h3>
      Две папки для <code>/data/homebrew</code>: <code>FAKE86921</code> запускает полноэкранное приложение, <code>FAKE86922</code> открывает браузерное.
    </td>
  </tr>
</table>

### Экраны браузерного приложения

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/spiele.jpg" alt="Библиотека игр"></td>
    <td width="50%"><img src="docs/images/en/ps4-von-usb.jpg" alt="Игры PS4 PKG с USB"></td>
  </tr>
  <tr>
    <td align="center"><sub>Игры: библиотека в компактном виде с запуском, копированием, конвертацией</sub></td>
    <td align="center"><sub>PS4 PKG с USB: fake PKG без установки</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/spielzeit.jpg" alt="Время игры"></td>
    <td><img src="docs/images/en/dateimanager.jpg" alt="Файловый менеджер"></td>
  </tr>
  <tr>
    <td align="center"><sub>Время игры с дневным графиком и температурами</sub></td>
    <td align="center"><sub>Файловый менеджер для консоли и USB-накопителей</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/payloads.jpg" alt="Пейлоады"></td>
    <td><img src="docs/images/en/system.jpg" alt="Система"></td>
  </tr>
  <tr>
    <td align="center"><sub>Пейлоады: профили, запущенные и сохранённые</sub></td>
    <td align="center"><sub>Система: консоль, сеть, экран</sub></td>
  </tr>
</table>

<details>
<summary><b>Другие экраны</b> (охлаждение подробно, сохранения, пакеты, профиль, журнал, телефон)</summary>
<br>
<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung-diagramme.jpg" alt="Кривая вентилятора, история температуры и датчики"></td>
    <td width="50%"><img src="docs/images/en/spielstaende.jpg" alt="Резервное копирование сохранений"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/pakete.jpg" alt="Установка пакетов"></td>
    <td><img src="docs/images/en/profil.jpg" alt="Профиль с 30 встроенными изображениями"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/protokoll.jpg" alt="Журнал"></td>
    <td align="center"><img src="docs/images/en/kuehlung-mobil.jpg" alt="Охлаждение на телефоне" width="240"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/spiele-gross.jpg" alt="Игры в крупном виде"></td>
    <td align="center" valign="middle"><sub>Игры в крупном виде (по умолчанию): большие обложки, кнопки с подписями (переключается на странице «Игры»)</sub></td>
  </tr>
</table>
<sub>Все изображения с примерными данными и вымышленными играми, сняты в версии 1.99.0; интерфейс показан на английском.</sub>
</details>

### Экраны полноэкранного приложения

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-spiele.jpg" alt="Полноэкранное приложение: игры"></td>
    <td width="50%"><img src="docs/images/en/vollbild-dateien.jpg" alt="Полноэкранное приложение: файловый менеджер"></td>
  </tr>
  <tr>
    <td align="center"><sub>Игры: библиотека с запуском, подробностями и действиями</sub></td>
    <td align="center"><sub>Файловый менеджер: папка на USB-накопителе</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-payloads.jpg" alt="Полноэкранное приложение: пейлоады"></td>
    <td width="50%"><img src="docs/images/en/vollbild-spielzeit.jpg" alt="Полноэкранное приложение: время в игре"></td>
  </tr>
  <tr>
    <td align="center"><sub>Пейлоады: просмотр и завершение запущенных</sub></td>
    <td align="center"><sub>Время в игре с обзором по дням</sub></td>
  </tr>
</table>
<sub>Все изображения с примерными данными и вымышленными играми, сняты в версии 1.99.0; интерфейс показан на английском.</sub>

<details>
<summary><b>Все функции подробно</b></summary>

**Охлаждение**
- Удерживает целевую температуру (по умолчанию 66 °C, настраивается 50–91 °C) со скользящим средним, мёртвой зоной и трендом и меняет скорость только малыми шагами.
- Режимы тихий, сбалансированный и холодный, быстрый выбор и правила для отдельных игр.
- Начиная с температуры безопасности (по умолчанию 78 °C) вентилятор резко разгоняется; отдельный сторож вентилятора возвращает его консоли, если регулировка зависла, и держит полное охлаждение при перегреве. Без приложения консоль регулирует сама.
- Ночной режим: между двумя моментами времени действует более тихая цель; время берётся с устройства, на котором открыта страница.
- Защита от перегрева (по умолчанию выключена, включаете вы): выключает консоль, если самый горячий датчик держится 15 секунд на 95 °C или 5 минут на 85 °C при уже полностью работающем вентиляторе; оба порога настраиваются, за десять секунд приходит предупреждение.
- Самотест вентилятора одной кнопкой и выученная минимальная скорость консоли (20 % в покое, 34 % в игре), которая видна в диагностике.

**Игры**
- Запуск (из браузера консоли страница закрывается сразу), закрытие, удаление (сначала спрашивает), перенос или распаковка с ShadowMountPlus; копирование на другой накопитель как игра для ShadowMountPlus (`homebrew`), для Kraken Mount (`Kraken-Games`) или как резервная копия.
- Конвертация в образы exFAT, ffpkg и ffpfsc без ПК (те же три цели); всё перечитывается и проверяется, с файлом `.sha256`, а неподписанные исполняемые файлы PS5 получают поддельную подпись. Кроме того, отладочный FPKG (`.pkg`) для Kraken Mount, который записывает встроенный Dump Forge (quer3q).
- Пакеты LZ4 и zstd, индекс AMPR, APR-EMU (ampr_emu и AMPR EMU NG), заглушка PlayGo и модули DLC для каждой игры; проверка, распаковка и исправление образов.
- PS4 PKG с USB: fake PKG PS4 с USB-накопителя в библиотеку без установки (PS4Mount от gasb07; по умолчанию выключен).
- KrakenMount: запуск FPKG, папок игр и образов из папок `Kraken-Games` без установки через Kraken Mount от quer3q (встроен, по умолчанию выключен). Индикатор на вкладке показывает, какая программа какими папками владеет. Вместе с ShadowMountPlus:
  - **ShadowMountPlus запущен, Kraken Mount включён в приложении:** оба работают одновременно. ShadowMountPlus использует обычные папки игр (`homebrew`, `etaHEN/games`), Kraken Mount — только игры из папок `Kraken-Games`.
  - **Kraken Mount включён в приложении, ShadowMountPlus не загружен:** Kraken Mount запускает также игры из `homebrew` и `etaHEN/games`.
  - **Kraken Mount отправлен отдельно как payload (в приложении не включён):** он не должен работать рядом с ShadowMountPlus, иначе Kraken Mount не заработает и не запустит ни одной игры.
- Disc: показывает, какой диск лежит в дисководе (PS2/PS3/PS4/PS5, ID заголовка), создаёт образ DVD PS2 и дисков PS3 с CRC-32, MD5 и SHA-1, при желании с проверкой по Redump (по мотивам ps-disc-detect), и делает дамп установленных с диска игр PS5 и PS4 на накопитель как резервную копию.
- Время игры с температурами, резервное копирование и восстановление сохранений, поиск, разделение и установка пакетов, история всех операций.

**Управление**
- Файловый менеджер: просмотр, правка, скачивание и загрузка (в том числе целых папок), создание папок, переименование, копирование, перемещение, удаление — везде, со скоростью и оставшимся временем при копировании; удаление сначала спрашивает и называет, что будет удалено. Поиск по имени в папке или ниже (и по всему накопителю), а папки с ID игры в имени показывают название игры.
- Накопители NTFS (Windows): чтение и запись флешек и дисков NTFS в файловом менеджере (загрузка, новые папки, копирование, перемещение, удаление; без переименования и замены), извлечение без ShadowMountPlus (драйвер из PS5-NTFS-BROWSER от abcde6543).
- Пейлоады: просмотр и остановка запущенных, запуск своих `.elf` из папки или с USB, профили как последовательность запуска; загрузка и обновление пейлоадов из списка Payload Manager от itsPLK и из списка strongt1me (с проверкой SHA-256).
- Профиль: отображаемое имя и изображение профиля (30 встроенных изображений или свой файл); активация офлайн-аккаунта (как в OffAct) и запись поддельного входа (np-fake-signin от earthonion).
- Оформление: стандартное, светлое, тёмное и оптимальное (быстрее всего рисуется, рассчитано на телевизор); каждое устройство запоминает свой выбор.
- Система: модель, прошивка, время работы, хранилище, сеть; сырые датчики и диагностика в режиме эксперта.
- Шапка на каждой странице: режим покоя, перезагрузка, выключение, безопасный режим (по одному щелчку).

**Техника**
- Собственный HTTP-сервер без сторонних библиотек, документированный [JSON-интерфейс](docs/API.md), настройки в `/data/PS5-Cooling-Center/config.json`.
- Без доступа к интернету, кроме нажатия кнопки: «Скачать пейлоады» и кнопки для более новых выпусков AMPR EMU NG, Kraken Mount или Dump Forge загружают с GitHub. В остальном приложение общается только с программами на консоли и с браузерами в домашней сети.

</details>

## Быстрый старт

1. Скачайте `PS5_Cooling_System_Center_v<версия>.elf` из [Releases](../../releases).
2. Отправьте его на консоль (загрузчик ELF, порт **9021**), например:
   ```bash
   nc -q0 <IP-PS5> 9021 < PS5_Cooling_System_Center_v2.12.0.elf
   ```
3. Откройте **`http://<IP-PS5>:8086`** в браузере (адрес также показывает уведомление вверху слева на ТВ).

> [!TIP]
> **Запуск без отправки:** распакуйте `FAKE86921.zip` (полноэкранное приложение с геймпадом) и/или `FAKE86922.zip` (веб-интерфейс в браузере) из релиза и скопируйте папки в `/data/homebrew/`. ShadowMountPlus (без него — включённый Kraken Mount) создаст плитки; одно нажатие запускает приложение.

> [!IMPORTANT]
> Одновременно может работать только **один** экземпляр, иначе две программы будут спорить за вентилятор. Старый экземпляр можно остановить на странице «Пейлоады». Подробнее в [LIESMICH](docs/LIESMICH.txt) (на немецком).

> [!WARNING]
> **ShadowMountPlus и Kraken Mount:** если Kraken Mount включён в приложении, ShadowMountPlus спокойно работает рядом (подробности — в пункте KrakenMount списка функций). ELF Kraken Mount, который вы отправляете на консоль сами, **нельзя** запускать рядом с ShadowMountPlus: он не заработает и не запустит ни одной игры. Сначала завершите ShadowMountPlus или включите Kraken Mount в приложении.

## Требования

| | |
| --- | --- |
| **Консоль** | PS5 с джейлбрейком и загрузчиком ELF на порту 9021 ([elfldr](https://github.com/ps5-payload-dev/elfldr) или аналог) |
| **Прошивка** | **Поддержка FW 1.00–14.22** |
| **Проверено** | PS5 Pro (CFI-7021) и PS5 Slim (CFI-2116), прошивка 12.00; по сообщениям нескольких пользователей работает и на 4.xx–10.xx, и на 13.60 |
| **Вентилятор** | [kstuff](https://github.com/EchoStretch/kstuff-lite) (без него работают датчики и интерфейс, но не регулировка) |
| **Сеть** | Браузер в той же сети или браузер самой консоли |
| **Необязательно** | [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) для переноса, распаковки и плиток запуска; без него игры из его папок запускает встроенный Kraken Mount |

<details>
<summary>Прошивка и SDK подробно</summary>

ELF собран с PS5 payload SDK **v0.50**, стартовый код которого знает все прошивки **с 1.00 до 14.22**. Прошивка, которую стартовый код не знает, не доходит до `main()`: программа вообще не запускается и ничего не пишет в журнал. Температура GPU есть только на Pro.
</details>

## Использование

| Страница | Содержание |
| --- | --- |
| **Охлаждение** | Состояние, история, датчики, целевая температура, режим, профили для игр с предложениями |
| **Игры** | Библиотека, время игры, сохранения, пакеты, PS4 PKG с USB, KrakenMount, Disc (при наличии дисковода), резервные копии, история |
| **Файловый менеджер** | Папки консоли и накопителей (и NTFS), поиск |
| **Пейлоады** | Запущенные, сохранённые и лежащие на USB пейлоады, профили, загрузка пейлоадов |
| **Система** | Консоль, хранилище, сеть, диагностика |
| **Профиль** | Отображаемое имя, изображение профиля, офлайн-аккаунт, поддельный вход |
| **Журнал** | События приложения и журнал ядра в реальном времени |
| **Благодарности** | Спасибо разработчикам; плюс **руководство** и **FAQ** на семи языках |

**С геймпада (браузер консоли):** L1 / R1 предыдущая / следующая страница · L2 / R2 прокрутка вверх / вниз · Mute дважды: температура и вентилятор на ТВ.

> [!WARNING]
> У интерфейса **нет входа**: любое устройство домашней сети может читать и изменять. Не настраивайте проброс порта 8086. Чтобы разрешить только браузер консоли, задайте `bind_address` = `127.0.0.1`. Подробности в [руководстве](docs/HANDBUCH.md#zugriff-und-sicherheit-im-heimnetz) и в [политике безопасности](SECURITY.md).

## Документация

| Документ | Содержание |
| --- | --- |
| [Руководство](docs/HANDBUCH.md) | Подробное использование (на немецком; также в приложении, на семи языках) |
| [API](docs/API.md) | Все конечные точки и поля настроек |
| [Разработка](docs/ENTWICKLUNG.md) | Сборка, отправка, поиск ошибок, структура кода |
| [Изменения](CHANGELOG.md) | Что изменилось в какой версии |
| [Журнал решений](docs/ERWEITERUNGEN.md) | Почему сделано так, что было измерено |
| [Сторонние компоненты](THIRD_PARTY_NOTICES.md) | Заимствованный код и его лицензии |
| [Участие](CONTRIBUTING.md) · [Безопасность](SECURITY.md) | Вклад и сообщения об уязвимостях |

<details>
<summary><b>Сборка из исходного кода</b></summary>

Нужен [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) **v0.50**; сборка проверяет, что он знает все прошивки от 1.00 до 14.22, и иначе останавливается. В Windows достаточно Git Bash с GNU Make и LLVM 21:

```bash
tools/build-windows.sh
```

В Linux или WSL:

```bash
export PS5_PAYLOAD_SDK=$HOME/ps5sdk/sdk
make
```

Результат — `PS5_Cooling_Center.elf`; `tools/make_starter.sh` собирает обе плитки (нужен WSL). Остальное в [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md).
</details>

## Правовая информация и отказ от ответственности

> [!CAUTION]
> **Не официальный продукт, без пиратства, без ответственности.** Проект никак не связан с правообладателями консоли. Он не содержит игр, прошивок и чужих ключей (только общеизвестный ключ для самостоятельно собранных тестовых пакетов, см. THIRD_PARTY_NOTICES.md); дамп (вкладка Disc) лишь позволяет вашей консоли расшифровать установленные на ней игры для резервной копии. Проект ничего не скачивает из интернета, кроме списков пейлоадов с файлами и более новых выпусков AMPR EMU NG, Kraken Mount и Dump Forge с GitHub — по нажатию кнопки. Модификация консоли может стоить гарантии и аккаунта; риск несёт тот, кто это делает. Программа предоставляется **без каких-либо гарантий**.

<details>
<summary>Полный текст</summary>

> Этот раздел — общая информация, а не юридическая консультация. Каждый, кто использует проект, сам отвечает за то, чтобы его использование было допустимо в его стране и перед его контрагентами.

- **Не официальный продукт.** «PlayStation», «PS5» и соответствующие логотипы — товарные знаки их владельцев. Проект никак не связан с ними и не поддерживается и не одобряется ими. Остальные названия принадлежат их владельцам.
- **Своя консоль — своя ответственность.** Программа работает только на консоли, которую владелец изменил сам. Модификация может нарушать условия использования и привести к потере гарантии, блокировке аккаунта или консоли, а в некоторых странах — к правовым последствиям. Риск несёт тот, кто модифицирует консоль и использует эту программу.
- **Без пиратства.** Проект **не** предназначен для получения, распространения или использования пиратских копий и не поддерживает этого. Копирование, перенос и конвертация работают только с играми, которые уже есть на вашей консоли, и предназначены для резервных копий легально приобретённых игр. Поиск, разделение, установка и подключение пакетов с USB работают только с пакетами, которые вы сами положили на консоль или накопитель; приложение ничего не добывает. Распространение защищённого авторским правом контента в большинстве стран преследуется по закону. Помощи в этом здесь нет, в issues тоже.
- **Никаких чужих системных файлов в репозитории.** Системные библиотеки, прошивки и проприетарные файлы SDK не поставляются и не принимаются (см. [CONTRIBUTING](CONTRIBUTING.md)). 30 изображений профиля созданы автором.
- **Без гарантий и ответственности.** Программа вмешивается в управление вентилятором и системные функции консоли. Она предоставляется как есть, **без каких-либо гарантий** (GNU GPL, разделы 15 и 16). Автор не отвечает за ущерб консолям, данным или аккаунтам. Запылённая консоль охлаждается хуже, как бы ни регулировался вентилятор.
- **Конфиденциальность.** История, журнал и настройки остаются на консоли в `/data/PS5-Cooling-Center/`. Приложение не отправляет данные в интернет. Единственное исключение — в браузере: страница «Credits» один раз загружает маленький значок с github.com, чтобы понять, есть ли у браузера интернет; только тогда ссылки становятся кликабельными.
- **Сторонние проекты** распространяются под своими лицензиями, см. [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
</details>

## Участие и сообщения об ошибках

Ошибки и пожелания приветствуются в виде [issue](../../issues), с моделью консоли, прошивкой, версией и экспортированным журналом (страница «Журнал»). Вклад: [CONTRIBUTING.md](CONTRIBUTING.md). Об уязвимостях сообщайте, как описано в [SECURITY.md](SECURITY.md).

## Авторы и благодарности

Этот проект стоит на плечах сообщества PS5-homebrew. **Спасибо!** Особая благодарность **[Gezine](https://github.com/Gezine)**: без работы Gezine на многих консолях не работал бы ни один homebrew, а значит, и это приложение.

<details>
<summary><b>Платформа и инструменты</b></summary>

- **John Törnblom и все участники [ps5-payload-dev](https://github.com/ps5-payload-dev)**: [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), загрузчик [elfldr](https://github.com/ps5-payload-dev/elfldr), [klogsrv](https://github.com/ps5-payload-dev/klogsrv), [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv), [websrv](https://github.com/ps5-payload-dev/websrv) и [OffAct](https://github.com/ps5-payload-dev/offact) (активация офлайн-аккаунта, перенесена на C).
- **Разработчики kstuff**: [sleirsgoevy](https://github.com/sleirsgoevy), [EchoStretch](https://github.com/EchoStretch) и [drakmor](https://github.com/drakmor) ([kstuff-lite](https://github.com/EchoStretch/kstuff-lite)). Без kstuff не было бы доступа к контроллеру вентилятора.
</details>

<details>
<summary><b>Код из других проектов (перенесённый или встроенный)</b></summary>

- **[gasb07](https://github.com/gasb07), [PS4Mount](https://github.com/gasb07/ps4mount)** (GPL-3.0): fake PKG PS4 PKG с USB без установки; код встроен как вкладка «PS4 PKG с USB».
- **[RenanGBarreto](https://github.com/RenanGBarreto), [rdmrocha](https://github.com/rdmrocha) и участники [MkPFS](https://github.com/PSBrew/MkPFS)** ([PSBrew](https://github.com/PSBrew), GPL-3.0): образы exFAT, PFS и PFSC.
- **[SvenGDK](https://github.com/SvenGDK), [UFS2Tool](https://github.com/SvenGDK/UFS2Tool)** (BSD-2-Clause): образец для записи UFS2/ffpkg.
- **[drakmor](https://github.com/drakmor)**: [ampr_emu](https://github.com/drakmor/ampr_emu) (LZ4-ассет-паки, APR-EMU), [pgo_stub](https://github.com/drakmor/pgo_stub) и [dlc_emu](https://github.com/drakmor/dlc_emu) (встроенные сборки, GPL-3.0).
- **[quer3q](https://github.com/quer3q)** (GPL-3.0-or-later): [AMPR EMU NG](https://github.com/quer3q/ampr-emu-ng), развитие ampr_emu, которое читает и пакеты zstd (встроены 0.5.3 и 0.5.2, более новые — по запросу); [Kraken Mount](https://github.com/quer3q/kraken-mount), программа за вкладкой «KrakenMount» (встроена, изменена в нескольких байтах, чтобы работать рядом с ShadowMountPlus); [Dump Forge](https://github.com/quer3q/ps5-dump-forge), движок FPKG и упаковки при конвертации (встроен без изменений). Пакеты zstd и поддельная подпись приложения следуют их форматам.
- **BlackBearReloaded, ps5-homebrew-ui, ps5-opengl и ps5-native-app-boilerplate** (GPL-3.0): полноэкранное приложение построено на ps5-homebrew-ui (из сохранённой копии [JMUtechnologies](https://github.com/JMUtechnologies/ps5-homebrew-ui)), плитка браузера — по образцу boilerplate.
- **[itsPLK](https://github.com/itsPLK), [ps5-pkg-manager](https://github.com/itsPLK/ps5-pkg-manager)** (GPL-3.0): структура пакетов и процесс установки (собственный код по этому образцу).
- **[phantomptr](https://github.com/phantomptr), [ps5upload](https://github.com/phantomptr/ps5upload)** (GPL-3.0): функция профиля и формат изображения профиля; способ чтения температуры USB-накопителя (SCSI LOG SENSE, страница 0x0D).
- **[EchoStretch](https://github.com/EchoStretch) и slopmaster33, [ps5-app-dumper](https://github.com/EchoStretch/ps5-app-dumper)** 2.10 (GPL-3.0-or-later): основа дампа на вкладке Disc, перенесена и переписана для приложения (с self pager от [idlesauce](https://github.com/idlesauce), структуры SELF по PS5-SELF-Decrypter от Cryptogenic).
- **slopmaster33, webhb** (GPL-3.0): QR-кодировщик.
- **[danthespal](https://github.com/danthespal), [MkPFS.CSharp](https://github.com/danthespal/MkPFS.CSharp)** (GPL-3.0): четыре проверенных профиля LZ4 (ASTRO BOT, EA Sports UFC 6, движок Insomniac, движок Unity), встроены без изменений.
- **[Knutwurst](https://github.com/knutwurst), [PatchDL](https://github.com/knutwurst/ps5-patchdl)** (GPL-3.0): собственное разрешение имён и HTTPS-загрузка приложения (для загрузок с GitHub).
- **[abcde6543](https://github.com/abcde6543), [PS5-NTFS-BROWSER](https://github.com/abcde6543/PS5-NTFS-BROWSER)** (GPL-3.0-or-later): драйвер NTFS (чтение и запись) для накопителей NTFS в файловом менеджере, встроен (v1.4.0) с добавленными проверками, кэшем записи и обработкой журнала.
- **[BearSSL](https://bearssl.org/)** 0.6 (Thomas Pornin, MIT): TLS для загрузок с GitHub.
- **[Eric Biggers](https://github.com/ebiggers), [libdeflate](https://github.com/ebiggers/libdeflate)** (MIT) · **[Dave Gamble](https://github.com/DaveGamble), [cJSON](https://github.com/DaveGamble/cJSON)** (MIT) · **[LZ4](https://github.com/lz4/lz4)** (BSD-2-Clause) · **[zstd](https://github.com/facebook/zstd)** (BSD-3-Clause) · **[SQLite](https://sqlite.org/)** (общественное достояние) · **stb_image** (Sean Barrett, общественное достояние или MIT; полноэкранное приложение).
</details>

<details>
<summary><b>Сотрудничество, знания и образцы</b></summary>

- **[drakmor](https://github.com/drakmor)**: [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) (подключение, перенос, распаковка игр) и [ps5-hwinfo](https://github.com/drakmor/ps5-hwinfo) (линии питания, частоты).
- **V-10, [exFAT2AMPR](https://github.com/exFAT2AMPR/exfat2ampr)**: список для «Автоматически», запись для создания профилей, поддержка плагинов игр.
- **theghostonline (Husam Osman), PS5 LZ4 Compression**: файлы, которые при упаковке должны оставаться отдельно, права 0777, исправление при проверке пакетов, выбор проверенных профилей.
- **[kerrdec97](https://github.com/kerrdec97), [exFAT Image Builder](https://github.com/kerrdec97/ps5-exfat-builder)**: параметры для образов `.ffpkg`.
- **[itsPLK](https://github.com/itsPLK)**: [ps5-unified-autoloader](https://github.com/itsPLK/ps5-unified-autoloader) и [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) (образец и список для «Скачать пейлоады», [ps5-payloads-mirror](https://github.com/itsPLK/ps5-payloads-mirror)).
- **[StonedModder](https://github.com/StonedModder), [ps-game-state-lib](https://github.com/StonedModder/ps-game-state-lib)** (MIT): определение запущенной игры.
- **[earthonion](https://github.com/earthonion), [Garlic SaveMgr](https://github.com/earthonion/garlic-savemgr)**: образец для переноса сохранений на другую консоль (формат ZIP-файла с `chives.json`, путь через собственное монтирование консоли); код этого приложения написан заново. Кроме того, np-fake-signin 1.3, встроен без изменений для поддельного входа.
- **[etaHEN](https://github.com/etaHEN/etaHEN)** и **[onionHEN](https://github.com/aydencharles/onionHEN)**: системные вызовы, показания, FPS.
- **[Soniciso](https://git.etawen.dev/soniciso), [Elf Arsenal](https://git.etawen.dev/soniciso/elf-arsenal)**: образец для многих функций (код каждый раз написан заново).
- **BestPig, [BackPork](https://github.com/BestPig/BackPork)**: принцип библиотек-заменителей.
- **Juma Sayeh и Osama Abualia, PS5 Game Compressor**: идеи для проверки и конвертации (всё переписано; у его кода нет лицензии).
- **PS4FFPFSC** 0.2.9 (GPL-3.0-or-later): образец того, что нужно папке игры PS4, чтобы стать образом (переписано на C).
- **Transmission для PS5** (GPL-3.0-or-later): образец двух защит при извлечении (кто ещё держит файлы на накопителе открытыми, извлечение, которое не завершилось).
- **[Daniel Nylander](https://github.com/yeager)**: шведский перевод веб-интерфейса.
- **Драйвер Linux `hid-playstation`** (заряд DualSense) · **Xbox 360 DashLaunch** (идея спокойной регулировки) · **ps-disc-detect** (образец для вкладки Disc).
</details>

<details>
<summary><b>Спасибо сообществу</b></summary>

Их кода нет в этом приложении, но без их общей работы сцены не было бы в таком виде: [owendswang](https://github.com/owendswang), [LightningMods](https://github.com/LightningMods), [Andy Nguyen / TheFloW](https://github.com/TheOfficialFloW), [Specter](https://github.com/Cryptogenic), [ChendoChap](https://github.com/ChendoChap), [flatz](https://github.com/flatz), [Al Azif](https://github.com/Al-Azif), [zecoxao](https://github.com/zecoxao), [ArkSama](https://github.com/ArkSama), [nexgen999](https://github.com/nexgen999), [matem6](https://github.com/matem6), [Phoenixx1202](https://github.com/Phoenixx1202), [SiSTR0](https://github.com/SiSTR0) — и всем остальным, кто помогает кодом, тестами, инструкциями или ответами. В приложении все они указаны с изображением на странице «Благодарности».
</details>

Если вас здесь нет или вы описаны неверно, сообщите — список будет с радостью дополнен.

## Лицензия

Copyright © 2026 strongt1me · **GNU General Public License v3.0 или более поздняя**, см. [LICENSE](LICENSE). До 1.45.1 проект был под MIT; с 1.46.0 — GPL-3.0-or-later, так как содержит части из проектов под GPL (подробности в [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).

<sub>Этот README есть также на [Deutsch](README.de.md), [English](README.md), [Italiano](README.it.md), [Español](README.es.md), [Français](README.fr.md) и [Svenska](README.sv.md). Руководство и FAQ прилагаются к каждому релизу на всех семи языках.</sub>
