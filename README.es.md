<div align="center">

<img src="docs/images/header.jpg" alt="PS5 Cooling &amp; System Center - Pro" width="860">

# PS5 Cooling & System Center - Pro

**Control del ventilador, supervisión de temperatura y centro de sistema para la PlayStation 5 con jailbreak,<br>desde un navegador (consola, móvil, PC) o como aplicación a pantalla completa en el televisor con el mando, en siete idiomas.**

![Versión](https://img.shields.io/badge/Versi%C3%B3n-2.17.6-1f6feb)
![Firmware](https://img.shields.io/badge/FW-1.00%20a%2014.42%20compatible-2ea44f)
![Licencia](https://img.shields.io/badge/Licencia-GPL--3.0--or--later-blue)
![Plataforma](https://img.shields.io/badge/Plataforma-PS5%20Payload-003791)
![Idiomas](https://img.shields.io/badge/Idiomas-DE%20%C2%B7%20EN%20%C2%B7%20IT%20%C2%B7%20ES%20%C2%B7%20FR%20%C2%B7%20RU%20%C2%B7%20SV-lightgrey)

[Funciones](#funciones) · [Inicio rápido](#inicio-rápido) · [Requisitos](#requisitos) · [Uso](#uso) · [Documentación](#documentación) · [Aviso legal](#aviso-legal-y-exención-de-responsabilidad) · [Créditos](#créditos-y-agradecimientos)

[Deutsch](README.de.md) · [English](README.md) · [Italiano](README.it.md) · **Español** · [Français](README.fr.md) · [Русский](README.ru.md) · [Svenska](README.sv.md)

<img src="docs/images/en/kuehlung.jpg" alt="Refrigeración: temperatura, ventilador, juego en marcha, temperatura objetivo y modo" width="860">

</div>

Un payload homebrew (ELF) que lee los sensores de temperatura de la PS5, regula el ventilador con una curva de confort silenciosa y ajustable e incluye una aplicación de navegador y una aplicación a pantalla completa. Además: gestión de juegos, archivos, payloads y perfil. Todo funciona en la propia consola, sin PC y sin Internet.

## Dos interfaces

Una sola aplicación, dos formas de usarla. La aplicación a pantalla completa hace casi todo lo que hace la de navegador; solo subir y descargar archivos funciona únicamente en el navegador.

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung.jpg" alt="Aplicación de navegador: refrigeración"></td>
    <td width="50%"><img src="docs/images/en/vollbild-kuehlung.jpg" alt="Aplicación a pantalla completa: refrigeración"></td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🌐 Aplicación de navegador</h3>
      En el navegador de la consola o desde el móvil y el PC de la red doméstica: <code>http://&lt;PS5-IP&gt;:8086</code>. Con el mosaico <b>FAKE86922</b>, un toque abre el navegador de la consola con la aplicación. Cuatro diseños, siete idiomas, manual y FAQ integrados.
    </td>
    <td valign="top">
      <h3>📺 Aplicación a pantalla completa</h3>
      El mosaico <b>FAKE86921</b> del área de medios de la consola llena el televisor y se maneja solo con el mando, sin navegador. L1/R1 cambian de página, L2/R2 de vista, <b>X</b> abre o inicia, <b>Triángulo</b> muestra más, <b>Cuadrado</b> abre las acciones.
    </td>
  </tr>
</table>

## Funciones

<table>
  <tr>
    <td width="33%" valign="top">
      <h3>🌡️ Refrigeración</h3>
      Regulación silenciosa del ventilador hacia una temperatura objetivo (50–91 °C), modos, perfiles por juego (con sugerencias a partir de tus propias sesiones y su efecto medido), modo nocturno con objetivo más silencioso, autotest del ventilador, rampa de seguridad y vigilante del ventilador.
    </td>
    <td width="33%" valign="top">
      <h3>📊 Mediciones</h3>
      CPU, chip principal, GPU (Pro), ventilador, carga de núcleos, frecuencias, líneas de alimentación, fotogramas y batería del mando, con historial.
    </td>
    <td width="33%" valign="top">
      <h3>🎮 Juegos</h3>
      Iniciar, cerrar, copiar, mover, borrar, convertir a exFAT/ffpkg/ffpfsc/FPKG, paquetes LZ4 y zstd, APR-EMU, PlayGo. Vista grande (predeterminada) o compacta.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>💾 Jugar sin instalar</h3>
      FPKG de PS5, PKG falsos de PS4, carpetas de juego e imágenes, con el Kraken Mount integrado (quer3q).
    </td>
    <td valign="top">
      <h3>📦 Paquetes y partidas</h3>
      Buscar, dividir e instalar PKG; copiar y restaurar partidas guardadas y llevarlas a otra consola como ZIP; tiempo de juego con temperaturas.
    </td>
    <td valign="top">
      <h3>📁 Archivos y payloads</h3>
      Gestor de archivos para la consola y las unidades (también NTFS) con búsqueda; descargar payloads de dos listas (una es la del Payload Manager), iniciarlos y detenerlos, cargarlos en secuencia como perfiles.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🖥️ Sistema y registro</h3>
      Modelo, firmware, red, pantalla; registro de eventos y registro del kernel en directo con grabación.
    </td>
    <td valign="top">
      <h3>🕹️ Atajos del mando</h3>
      L1/R1 cambian de página, L2/R2 desplazan; pulsar dos veces Silencio muestra temperatura y ventilador en la TV.
    </td>
    <td valign="top">
      <h3>🚀 Mosaicos de inicio</h3>
      Dos carpetas para <code>/data/homebrew</code>: <code>FAKE86921</code> inicia la app a pantalla completa, <code>FAKE86922</code> abre la app de navegador.
    </td>
  </tr>
</table>

### Pantallas de la aplicación de navegador

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/spiele.jpg" alt="Biblioteca de juegos"></td>
    <td width="50%"><img src="docs/images/en/spiele-gross.jpg" alt="Juegos en vista grande"></td>
  </tr>
  <tr>
    <td align="center"><sub>Juegos: biblioteca en vista compacta con iniciar, copiar, convertir</sub></td>
    <td align="center"><sub>Juegos en vista grande (predeterminada): carátulas grandes, botones con texto (se cambia en la página Juegos)</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/spielzeit.jpg" alt="Tiempo de juego"></td>
    <td><img src="docs/images/en/dateimanager.jpg" alt="Gestor de archivos"></td>
  </tr>
  <tr>
    <td align="center"><sub>Tiempo de juego con gráfico diario y temperaturas</sub></td>
    <td align="center"><sub>Gestor de archivos para la consola y unidades USB</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/payloads.jpg" alt="Payloads"></td>
    <td><img src="docs/images/en/system.jpg" alt="Sistema"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: perfiles, en marcha y guardados</sub></td>
    <td align="center"><sub>Sistema: consola, red, pantalla</sub></td>
  </tr>
</table>

<details>
<summary><b>Más pantallas</b> (refrigeración en detalle, partidas, paquetes, perfil, registro, móvil)</summary>
<br>
<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung-diagramme.jpg" alt="Curva del ventilador, historial de temperatura y sensores"></td>
    <td width="50%"><img src="docs/images/en/spielstaende.jpg" alt="Copia de partidas guardadas"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/pakete.jpg" alt="Instalar paquetes"></td>
    <td><img src="docs/images/en/profil.jpg" alt="Perfil con 30 imágenes integradas"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/protokoll.jpg" alt="Registro"></td>
    <td align="center"><img src="docs/images/en/kuehlung-mobil.jpg" alt="Refrigeración en el móvil" width="240"></td>
  </tr>
</table>
<sub>Todas las imágenes con datos de ejemplo y juegos inventados, tomadas con la versión 1.99.0; la interfaz se muestra en inglés.</sub>
</details>

### Pantallas de la aplicación a pantalla completa

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-spiele.jpg" alt="Aplicación a pantalla completa: juegos"></td>
    <td width="50%"><img src="docs/images/en/vollbild-dateien.jpg" alt="Aplicación a pantalla completa: gestor de archivos"></td>
  </tr>
  <tr>
    <td align="center"><sub>Juegos: biblioteca con inicio, detalles y acciones</sub></td>
    <td align="center"><sub>Gestor de archivos: una carpeta de la unidad USB</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-payloads.jpg" alt="Aplicación a pantalla completa: payloads"></td>
    <td width="50%"><img src="docs/images/en/vollbild-spielzeit.jpg" alt="Aplicación a pantalla completa: tiempo de juego"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: ver y cerrar los que se están ejecutando</sub></td>
    <td align="center"><sub>Tiempo de juego con resumen diario</sub></td>
  </tr>
</table>
<sub>Todas las imágenes con datos de ejemplo y juegos inventados, tomadas con la versión 1.99.0; la interfaz se muestra en inglés.</sub>

<details>
<summary><b>Todas las funciones en detalle</b></summary>

**Refrigeración**
- Mantiene una temperatura objetivo (66 °C por defecto, ajustable 50–91 °C) con media móvil, zona muerta y tendencia, y cambia la velocidad solo en pasos pequeños.
- Modos silencioso, equilibrado y fresco, selección rápida y reglas por juego.
- A partir de la temperatura de seguridad (78 °C por defecto) el ventilador se acelera con fuerza; un vigilante del ventilador aparte lo devuelve a la consola si la regulación se bloquea y mantiene la refrigeración máxima ante un sobrecalentamiento. Sin la app, la consola regula sola.
- Modo nocturno: entre dos horas se aplica un objetivo más silencioso; la hora es la del dispositivo en el que está abierta la página.
- Protección contra sobrecalentamiento (desactivada de fábrica, la activas tú): apaga la consola si el sensor más caliente permanece 15 segundos en 95 °C, o 5 minutos en 85 °C mientras el ventilador ya está al máximo; ambos límites son ajustables y un aviso llega diez segundos antes.
- Autotest del ventilador con un botón y velocidad mínima de la consola aprendida (20 % en reposo, 34 % en juego), que aparece en el diagnóstico.

**Juegos**
- Iniciar (desde el navegador de la consola la página se cierra al instante), cerrar, borrar (pregunta antes), mover o descomprimir con ShadowMountPlus; copiar a otra unidad como juego para ShadowMountPlus (`homebrew`), para Kraken Mount (`Kraken-Games`) o como copia de seguridad.
- Convertir a imágenes exFAT, ffpkg y ffpfsc sin PC (los mismos tres destinos); todo se relee y comprueba, con un archivo `.sha256`, y los ejecutables de PS5 sin firmar reciben una firma falsa. Además, un FPKG de depuración (`.pkg`) para Kraken Mount, escrito por el Dump Forge integrado (quer3q).
- Paquetes LZ4 y zstd, índice AMPR, APR-EMU (ampr_emu y AMPR EMU NG), stub de PlayGo y módulos DLC por juego; comprobar, descomprimir y reparar imágenes.
- KrakenMount: juega FPKG, carpetas de juego e imágenes desde las carpetas `Kraken-Games` sin instalarlos, con Kraken Mount de quer3q (integrado, desactivado de fábrica). Desde Kraken Mount 0.5.0 también juegos de PS4: paquetes de juego de PS4 con firma falsa (`.pkg`), carpetas de juego de PS4 e imágenes, desde cualquier unidad (SSD interna, USB o M.2). Los juegos que registró PS4Mount en versiones anteriores de la app se pasan a Kraken Mount con un botón en la pestaña (el juego, las actualizaciones y los DLC se mueven a `Kraken-Games`). Un piloto en la pestaña indica qué programa tiene qué carpetas. Junto con ShadowMountPlus:
  - **ShadowMountPlus en marcha y Kraken Mount activado en la app:** ambos funcionan a la vez. ShadowMountPlus usa las carpetas de juego habituales (`homebrew`, `etaHEN/games`); Kraken Mount solo los juegos de las carpetas `Kraken-Games`.
  - **Kraken Mount activado en la app, ShadowMountPlus no cargado:** Kraken Mount también inicia los juegos de `homebrew` y `etaHEN/games`.
  - **Kraken Mount enviado aparte como payload (no activado en la app):** no debe funcionar junto a ShadowMountPlus; de lo contrario Kraken Mount no funciona y no inicia ningún juego.
- Disc: muestra qué disco hay en la unidad (PS2/PS3/PS4/PS5, ID de título), crea una imagen de DVD de PS2 y discos de PS3 con CRC-32, MD5 y SHA-1, comprobada con Redump si se desea (según ps-disc-detect), y vuelca a una unidad como copia de seguridad los juegos de PS5 y PS4 instalados desde disco.
- Tiempo de juego con temperaturas, copia y restauración de partidas, buscar, dividir e instalar paquetes, historial de todas las tareas.

**Gestión**
- Gestor de archivos: ver, editar, descargar y subir (también carpetas enteras), crear carpetas, cambiar nombre, copiar, mover, eliminar – en todas partes, con velocidad y tiempo restante al copiar; eliminar pregunta primero y nombra lo que se borrará. Búsqueda por nombre en la carpeta o debajo de ella (también en toda la unidad), y las carpetas con un ID de título como nombre muestran el título del juego.
- Unidades NTFS (Windows): leer y escribir memorias y discos NTFS en el gestor de archivos (subir, crear carpetas, copiar, mover, eliminar; sin cambiar nombre ni reemplazar), expulsar sin ShadowMountPlus (controlador de PS5-NTFS-BROWSER de abcde6543).
- Payloads: ver y detener los que están en marcha, iniciar `.elf` propios desde una carpeta o un USB, perfiles como secuencia de inicio; descargar y actualizar los payloads de la lista del Payload Manager de itsPLK y de la lista de strongt1me (con comprobación SHA-256).
- Perfil: nombre visible e imagen de perfil (30 imágenes integradas o un archivo propio); activar una cuenta sin conexión (como OffAct) y escribir un inicio de sesión falso (np-fake-signin de earthonion).
- Diseño: estándar, claro, oscuro y óptimo (el más rápido de dibujar, pensado para el televisor); cada dispositivo recuerda su elección.
- Sistema: modelo, firmware, tiempo activo, almacenamiento, red; sensores en bruto y diagnóstico en modo experto.
- Cabecera en cada página: modo reposo, reiniciar, apagar, modo seguro (un clic cada uno).

**Técnica**
- Servidor HTTP propio sin bibliotecas externas, [interfaz JSON](docs/API.md) documentada, ajustes en `/data/PS5-Cooling-Center/config.json`.
- Poco acceso a Internet. Por sí sola, la app solo pregunta a GitHub si hay una versión nueva de ella: poco después de iniciarse, una vez al día y al abrirla (como mucho cada diez minutos). Se puede desactivar en Sistema → Actualización de la app. Todo lo demás lo descarga solo cuando lo abres o lo pulsas: el catálogo de la página «Emuladores» (prosperostore.net o su copia en GitHub), las listas de payloads y los payloads, las actualizaciones de la app y una versión más reciente de AMPR EMU NG. Kraken Mount y Dump Forge están integrados en la app y no se descargan. Por lo demás, la app solo habla con programas de la consola y con los navegadores de tu red doméstica.

</details>

## Inicio rápido

1. Descargar `PS5_Cooling_System_Center_v<versión>.elf` de las [Releases](../../releases).
2. Enviarlo a la consola (cargador ELF, puerto **9021**), por ejemplo:
   ```bash
   nc -q0 <IP-PS5> 9021 < PS5_Cooling_System_Center_v2.17.6.elf
   ```
3. Abrir **`http://<IP-PS5>:8086`** en el navegador (la notificación arriba a la izquierda en la TV también muestra la dirección).

> [!TIP]
> **Iniciar sin enviar:** descomprime `FAKE86921.zip` (app a pantalla completa con el mando) y/o `FAKE86922.zip` (interfaz web en el navegador) de la release y copia las carpetas a `/data/homebrew/`. ShadowMountPlus (sin él, Kraken Mount si está activado) crea los mosaicos; un toque inicia la app.

> [!IMPORTANT]
> Solo puede funcionar **una** instancia a la vez; si no, dos programas regulan el ventilador uno contra otro. Una instancia antigua se detiene en la página "Payloads". Más en el [LIESMICH](docs/LIESMICH.txt) (en alemán).

> [!WARNING]
> **ShadowMountPlus y Kraken Mount:** con Kraken Mount activado en la app, ShadowMountPlus puede funcionar a la vez sin problemas (detalles en KrakenMount, en la lista de funciones). Un ELF de Kraken Mount que envíes tú mismo a la consola **no** debe funcionar junto a ShadowMountPlus: no funcionaría y no iniciaría ningún juego. Cierra antes ShadowMountPlus o activa Kraken Mount en la app.

## Requisitos

| | |
| --- | --- |
| **Consola** | PS5 con jailbreak y cargador ELF en el puerto 9021 ([elfldr](https://github.com/ps5-payload-dev/elfldr) o similar) |
| **Firmware** | **Compatible con FW 1.00 a 14.42** |
| **Probado** | PS5 Pro (CFI-7021) y PS5 Slim (CFI-2116), firmware 12.00; varios usuarios informan que también funciona en 4.xx a 10.xx y en 13.60 |
| **Ventilador** | [kstuff](https://github.com/EchoStretch/kstuff-lite) (sin él funcionan sensores e interfaz, la regulación no) |
| **Red** | Un navegador en la misma red, o el navegador de la consola |
| **Opcional** | [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) para mover, descomprimir y los mosaicos de inicio; sin él, el Kraken Mount integrado juega sus carpetas |

<details>
<summary>Firmware y SDK en detalle</summary>

El ELF se compila con el PS5 payload SDK **v0.52** y su código de arranque más reciente (23.12.2026), que conoce todos los firmware **de 1.00 hasta 14.42**. Un firmware que el código de arranque no conoce nunca llega a `main()`: el programa no arranca y no escribe nada en el registro. La temperatura de la GPU solo existe en la Pro.
</details>

## Uso

| Página | Contenido |
| --- | --- |
| **Refrigeración** | Estado, historial, sensores, temperatura objetivo, modo, perfiles por juego con sugerencias |
| **Juegos** | Biblioteca, tiempo de juego, partidas, paquetes, KrakenMount, Disc (con unidad de disco), copias, historial |
| **Gestor de archivos** | Carpetas de la consola y de las unidades (también NTFS), búsqueda |
| **Payloads** | Payloads en marcha, guardados y en USB, perfiles, descargar payloads |
| **Sistema** | Consola, almacenamiento, red, diagnóstico |
| **Perfil** | Nombre visible, imagen de perfil, cuenta sin conexión, inicio de sesión falso |
| **Registro** | Eventos de la app y registro del kernel en directo |
| **Créditos** | Agradecimientos; además **manual** y **FAQ** en siete idiomas |

**Con el mando (navegador de la consola):** L1 / R1 página anterior / siguiente · L2 / R2 desplazar arriba / abajo · Silencio dos veces: temperatura y ventilador en la TV.

> [!WARNING]
> La interfaz **no tiene inicio de sesión**: cualquier dispositivo de la red doméstica puede leer y cambiar cosas. No configures reenvío del puerto 8086. Para permitir solo el navegador de la consola, pon `bind_address` en `127.0.0.1`. Detalles en el [manual](docs/HANDBUCH.md#zugriff-und-sicherheit-im-heimnetz) y en la [política de seguridad](SECURITY.md).

## Documentación

| Documento | Contenido |
| --- | --- |
| [Manual](docs/HANDBUCH.md) | Uso en detalle (en alemán; también en la app, en siete idiomas) |
| [API](docs/API.md) | Todos los endpoints y campos de configuración |
| [Desarrollo](docs/ENTWICKLUNG.md) | Compilar, enviar, resolver problemas, estructura del código |
| [Cambios](CHANGELOG.md) | Qué cambió en cada versión |
| [Registro de decisiones](docs/ERWEITERUNGEN.md) | Por qué las cosas son así, qué se midió |
| [Componentes de terceros](THIRD_PARTY_NOTICES.md) | Código adoptado y sus licencias |
| [Colaborar](CONTRIBUTING.md) · [Seguridad](SECURITY.md) | Aportaciones y aviso de vulnerabilidades |

<details>
<summary><b>Compilar desde el código fuente</b></summary>

Se necesita el [PS5 payload SDK](https://github.com/EchoStretch/sdk/releases/tag/v0.52) **v0.52** con el código de arranque para 14.42 (cómo incluirlo: [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md#bauen), en alemán); la compilación comprueba que conozca todos los firmwares de 1.00 a 14.42 y, si no, se detiene. En Windows basta Git Bash con GNU Make y LLVM 21:

```bash
tools/build-windows.sh
```

En Linux o WSL:

```bash
export PS5_PAYLOAD_SDK=$HOME/ps5sdk/sdk
make
```

El resultado es `PS5_Cooling_Center.elf`; `tools/make_starter.sh` crea los dos mosaicos (necesita WSL). Todo lo demás en [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md).
</details>

## Aviso legal y exención de responsabilidad

> [!CAUTION]
> **No es un producto oficial, sin piratería, sin responsabilidad.** Este proyecto no tiene relación con los titulares de los derechos de la consola. No contiene juegos, firmware ni claves ajenas (solo una clave públicamente conocida para paquetes de prueba propios, véase THIRD_PARTY_NOTICES.md); el volcado (pestaña Disc) solo hace que tu propia consola descifre los juegos instalados en ella, para una copia de seguridad. Por sí solo únicamente pregunta a GitHub por una versión nueva de la app (se puede desactivar); todo lo demás de Internet llega solo cuando tú lo pides: las listas de payloads con sus archivos, las actualizaciones de la app, el catálogo de emuladores con sus descargas y una versión más reciente de AMPR EMU NG. Modificar una consola puede costar la garantía y la cuenta; el riesgo es de quien lo hace. El programa se ofrece **sin ninguna garantía**.

<details>
<summary>Texto completo</summary>

> Esta sección es información general, no asesoramiento jurídico. Quien use el proyecto es responsable de que su uso esté permitido en su país y frente a sus socios contractuales.

- **No es un producto oficial.** "PlayStation", "PS5" y los logotipos correspondientes son marcas de sus respectivos titulares. Este proyecto no tiene relación con ellos y no está respaldado ni aprobado por ellos. Los demás nombres pertenecen a sus respectivos titulares.
- **Tu consola, tu responsabilidad.** El programa solo funciona en una consola modificada por su propietario. Modificarla puede infringir las condiciones de uso y suponer la pérdida de la garantía o el bloqueo de la cuenta o de la consola, y en algunos países consecuencias legales. El riesgo es de quien modifica la consola y usa este programa.
- **Sin piratería.** Este proyecto **no** sirve para obtener, distribuir o usar copias piratas, y no lo apoya. Copiar, mover y convertir solo actúan sobre juegos que ya están en tu consola y sirven para copias de seguridad de juegos adquiridos legalmente. Buscar, dividir, instalar y montar paquetes desde USB solo actúan sobre paquetes que tú mismo pusiste en la consola o en una unidad; la app no consigue ninguno. Distribuir contenido protegido por derechos de autor es delito en la mayoría de los países. Aquí no hay ayuda para ello, tampoco en las issues.
- **Ningún archivo de sistema ajeno en el repositorio.** Bibliotecas del sistema, firmware y archivos propietarios del SDK no se incluyen ni se aceptan (ver [CONTRIBUTING](CONTRIBUTING.md)). Las 30 imágenes de perfil las creó el autor.
- **Sin garantía, sin responsabilidad.** El programa interviene en el control del ventilador y en funciones del sistema de la consola. Se ofrece tal cual, **sin ninguna garantía** (GNU GPL, secciones 15 y 16). El autor no responde de daños en consolas, datos o cuentas. Una consola con polvo refrigera peor, se regule como se regule el ventilador.
- **Privacidad.** Historial, registro y ajustes se quedan en la consola en `/data/PS5-Cooling-Center/`. La app no envía nada de esto a Internet; la búsqueda de una versión nueva solo pregunta a GitHub por la última publicación. En el navegador, la página «Credits» carga una vez el pequeño icono de github.com para ver si el navegador tiene Internet; solo entonces se pueden pulsar los enlaces.
- **Los proyectos de terceros** tienen sus propias licencias, ver [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
</details>

## Colaborar y notificar errores

Errores y deseos son bienvenidos como [issue](../../issues), con modelo de consola, firmware, versión y el registro exportado (página "Registro"). Aportaciones: [CONTRIBUTING.md](CONTRIBUTING.md). Las vulnerabilidades se notifican como se describe en [SECURITY.md](SECURITY.md).

## Créditos y agradecimientos

Este proyecto se apoya en los hombros de la comunidad homebrew de PS5. **¡Gracias!** Un agradecimiento muy especial a **[Gezine](https://github.com/Gezine)**: sin el trabajo de Gezine no funcionaría ningún homebrew en muchas consolas, y por tanto tampoco esta app.

<details>
<summary><b>Plataforma y herramientas</b></summary>

- **John Törnblom y todos los colaboradores de [ps5-payload-dev](https://github.com/ps5-payload-dev)**: el [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), el cargador [elfldr](https://github.com/ps5-payload-dev/elfldr), [klogsrv](https://github.com/ps5-payload-dev/klogsrv), [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv), [websrv](https://github.com/ps5-payload-dev/websrv) y [OffAct](https://github.com/ps5-payload-dev/offact) (activación de cuentas sin conexión, portada a C).
- **Los desarrolladores de kstuff**: [sleirsgoevy](https://github.com/sleirsgoevy), [EchoStretch](https://github.com/EchoStretch) y [drakmor](https://github.com/drakmor) ([kstuff-lite](https://github.com/EchoStretch/kstuff-lite)). Sin kstuff no habría acceso al controlador del ventilador.
</details>

<details>
<summary><b>Código de otros proyectos (portado o incluido)</b></summary>

- **[gasb07](https://github.com/gasb07), [PS4Mount](https://github.com/gasb07/ps4mount)** (GPL-3.0): PKG falsos de PS4 sin instalar; el soporte de PS4 de Kraken Mount (desde 0.5.0) está portado de ps4mount.
- **[RenanGBarreto](https://github.com/RenanGBarreto), [rdmrocha](https://github.com/rdmrocha) y los colaboradores de [MkPFS](https://github.com/PSBrew/MkPFS)** ([PSBrew](https://github.com/PSBrew), GPL-3.0): imágenes exFAT, PFS y PFSC.
- **[SvenGDK](https://github.com/SvenGDK), [UFS2Tool](https://github.com/SvenGDK/UFS2Tool)** (BSD-2-Clause): modelo del escritor UFS2/ffpkg.
- **[drakmor](https://github.com/drakmor)**: [ampr_emu](https://github.com/drakmor/ampr_emu) (asset packs LZ4, APR-EMU), [pgo_stub](https://github.com/drakmor/pgo_stub) y [dlc_emu](https://github.com/drakmor/dlc_emu) (versiones integradas, GPL-3.0).
- **[quer3q](https://github.com/quer3q)** (GPL-3.0-or-later): [AMPR EMU NG](https://github.com/quer3q/ampr-emu-ng), una evolución de ampr_emu que también lee paquetes zstd (0.5.4 y 0.5.3 integradas, las más recientes a petición); [Kraken Mount](https://github.com/quer3q/kraken-mount), el programa detrás de la pestaña «KrakenMount» (incluida la versión publicada 0.6.4, que contiene seis correcciones de este proyecto, cambiada en unos pocos bytes para funcionar junto a ShadowMountPlus); [Dump Forge](https://github.com/quer3q/ps5-dump-forge), el motor de FPKG y de la compresión al convertir (incluido como compilación propia de la 0.7.3 que también escribe paquetes de PS4, con sus textos cambiados: ver THIRD_PARTY_NOTICES.md). Los paquetes zstd y la firma falsa de la app siguen sus formatos.
- **BlackBearReloaded, ps5-homebrew-ui, ps5-opengl y ps5-native-app-boilerplate** (GPL-3.0): la app a pantalla completa está construida sobre ps5-homebrew-ui (a partir de la copia conservada por [JMUtechnologies](https://github.com/JMUtechnologies/ps5-homebrew-ui)), el mosaico del navegador según el boilerplate.
- **[itsPLK](https://github.com/itsPLK), [ps5-pkg-manager](https://github.com/itsPLK/ps5-pkg-manager)** (GPL-3.0): estructura de los paquetes y proceso de instalación (código propio según este modelo).
- **[phantomptr](https://github.com/phantomptr), [ps5upload](https://github.com/phantomptr/ps5upload)** (GPL-3.0): función de perfil y formato de la imagen de perfil; el método para leer la temperatura de una unidad USB (SCSI LOG SENSE, página 0x0D).
- **[EchoStretch](https://github.com/EchoStretch) y slopmaster33, [ps5-app-dumper](https://github.com/EchoStretch/ps5-app-dumper)** 2.10 (GPL-3.0-or-later): la base del volcado en la pestaña Disc, adoptada y reescrita para la app (con el self pager de [idlesauce](https://github.com/idlesauce), estructuras SELF según PS5-SELF-Decrypter de Cryptogenic).
- **slopmaster33, webhb** (GPL-3.0): codificador QR.
- **[danthespal](https://github.com/danthespal), [MkPFS.CSharp](https://github.com/danthespal/MkPFS.CSharp)** (GPL-3.0): los cuatro perfiles LZ4 probados (ASTRO BOT, EA Sports UFC 6, motor de Insomniac, motor Unity), integrados sin cambios.
- **[Knutwurst](https://github.com/knutwurst), [PatchDL](https://github.com/knutwurst/ps5-patchdl)** (GPL-3.0): la resolución de nombres propia de la app y la descarga HTTPS (para las descargas desde GitHub).
- **[abcde6543](https://github.com/abcde6543), [PS5-NTFS-BROWSER](https://github.com/abcde6543/PS5-NTFS-BROWSER)** (GPL-3.0-or-later): el controlador NTFS (lectura y escritura) de las unidades NTFS del gestor de archivos, integrado (v1.4.0) con comprobaciones añadidas, una caché de escritura y el manejo del journal.
- **[BearSSL](https://bearssl.org/)** 0.6 (Thomas Pornin, MIT): TLS para las descargas desde GitHub.
- **[Eric Biggers](https://github.com/ebiggers), [libdeflate](https://github.com/ebiggers/libdeflate)** (MIT) · **[Dave Gamble](https://github.com/DaveGamble), [cJSON](https://github.com/DaveGamble/cJSON)** (MIT) · **[LZ4](https://github.com/lz4/lz4)** (BSD-2-Clause) · **[zstd](https://github.com/facebook/zstd)** (BSD-3-Clause) · **[SQLite](https://sqlite.org/)** (dominio público) · **stb_image** (Sean Barrett, dominio público o MIT; app a pantalla completa).
</details>

<details>
<summary><b>Colaboración, conocimientos y modelos</b></summary>

- **[drakmor](https://github.com/drakmor)**: [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) (montar, mover, descomprimir juegos) y [ps5-hwinfo](https://github.com/drakmor/ps5-hwinfo) (líneas de alimentación, frecuencias).
- **V-10, [exFAT2AMPR](https://github.com/exFAT2AMPR/exfat2ampr)**: lista para "Automático", grabación para crear perfiles, mantenimiento de los plugins de juegos.
- **theghostonline (Husam Osman), PS5 LZ4 Compression**: archivos que deben quedar sueltos al empaquetar, permisos 0777, reparación al comprobar los paquetes, elección de los perfiles probados.
- **[kerrdec97](https://github.com/kerrdec97), [exFAT Image Builder](https://github.com/kerrdec97/ps5-exfat-builder)**: parámetros para imágenes `.ffpkg`.
- **[itsPLK](https://github.com/itsPLK)**: [ps5-unified-autoloader](https://github.com/itsPLK/ps5-unified-autoloader) y [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) (modelo y lista para «Descargar payloads», [ps5-payloads-mirror](https://github.com/itsPLK/ps5-payloads-mirror)).
- **[StonedModder](https://github.com/StonedModder), [ps-game-state-lib](https://github.com/StonedModder/ps-game-state-lib)** (MIT): detección del juego en marcha.
- **[ItsBlurf](https://github.com/ItsBlurf), [BFpilot](https://github.com/ItsBlurf/BFpilot)** (MIT): modelo para la pantalla completa en el navegador de la consola (cómo encontrar y cambiar el tamaño de una tarjeta en el menú de la consola); la idea es de [owendswang](https://github.com/owendswang/ps5-web-browser-fullscreen).
- **[earthonion](https://github.com/earthonion), [Garlic SaveMgr](https://github.com/earthonion/garlic-savemgr)**: modelo para trasladar partidas guardadas a otra consola (formato del archivo ZIP con `chives.json`, camino mediante el montaje propio de la consola); el código de esta app está escrito de nuevo. Además, np-fake-signin 1.3, incluido sin cambios para el inicio de sesión falso.
- **[etaHEN](https://github.com/etaHEN/etaHEN)** y **[onionHEN](https://github.com/aydencharles/onionHEN)**: llamadas al sistema, mediciones, fotogramas.
- **[Soniciso](https://git.etawen.dev/soniciso), [Elf Arsenal](https://git.etawen.dev/soniciso/elf-arsenal)**: modelo de muchas funciones (código reescrito cada vez).
- **BestPig, [BackPork](https://github.com/BestPig/BackPork)**: el principio de las bibliotecas sustitutas.
- **Juma Sayeh y Osama Abualia, PS5 Game Compressor**: ideas para comprobar y convertir (todo reescrito; su código no tiene licencia).
- **PS4FFPFSC** 0.2.9 (GPL-3.0-or-later): modelo de lo que necesita una carpeta de juego de PS4 para convertirse en imagen (reescrito en C).
- **Transmission para PS5** (GPL-3.0-or-later): modelo para dos salvaguardas al expulsar (quién tiene aún archivos abiertos en la unidad, una expulsión que no terminó).
- **[Daniel Nylander](https://github.com/yeager)**: la traducción al sueco de la interfaz web.
- **Controlador Linux `hid-playstation`** (batería del DualSense) · **Xbox 360 DashLaunch** (la idea de la regulación tranquila) · **ps-disc-detect** (modelo para la pestaña Disc).
</details>

<details>
<summary><b>Gracias a la comunidad</b></summary>

Su código no está en esta app, pero sin su trabajo compartido la escena no existiría así: [owendswang](https://github.com/owendswang), [LightningMods](https://github.com/LightningMods), [Andy Nguyen / TheFloW](https://github.com/TheOfficialFloW), [Specter](https://github.com/Cryptogenic), [ChendoChap](https://github.com/ChendoChap), [flatz](https://github.com/flatz), [Al Azif](https://github.com/Al-Azif), [zecoxao](https://github.com/zecoxao), [ArkSama](https://github.com/ArkSama), [nexgen999](https://github.com/nexgen999), [matem6](https://github.com/matem6), [Phoenixx1202](https://github.com/Phoenixx1202), [SiSTR0](https://github.com/SiSTR0) – y a todos los demás que contribuyen con código, pruebas, guías o respuestas. En la app aparecen todos con imagen en la página "Créditos".
</details>

Si falta alguien o está mal descrito, avísanos: la lista se ampliará con gusto.

## Licencia

Copyright © 2026 strongt1me · **GNU General Public License v3.0 o posterior**, ver [LICENSE](LICENSE). Hasta la 1.45.1 el proyecto era MIT; desde la 1.46.0 es GPL-3.0-or-later porque contiene partes de proyectos GPL (detalles en [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).

<sub>Este README también está en [Deutsch](README.de.md), [English](README.md), [Italiano](README.it.md), [Français](README.fr.md), [Русский](README.ru.md) y [Svenska](README.sv.md). El manual y las FAQ acompañan a cada release en los siete idiomas.</sub>
