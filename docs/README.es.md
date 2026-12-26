# GTA VI Trainer

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | **Español** | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Un trainer para el modo de un jugador de GTA VI en Windows x64. Es un fork de [oakboat/gta6master](https://github.com/oakboat/gta6master) con mejoras.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Si el trainer hizo tu partida más divertida, invítame un café. Así las actualizaciones siguen llegando. ¡Muchas gracias por tu apoyo! ❤️</p>

<table align="center">
  <tr>
    <td align="center" width="50%"><img src="images/menu-favorites.png" alt="Favoritos"><br><em>Pestaña Favoritos: tus vehículos y opciones en un solo lugar</em></td>
    <td align="center" width="50%"><img src="images/menu-vehicle.png" alt="Vehículo"><br><em>Pestaña Vehículo: genera entre 329 modelos</em></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/snow-night.jpg" alt="Nieve de noche"><br><em>Nieve de noche (pestaña Mundo)</em></td>
    <td align="center" width="50%"><img src="images/snow-day.jpg" alt="Nieve de día"><br><em>Nieve de día (pestaña Mundo)</em></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/snow-tracks.jpg" alt="Marcas de neumáticos en la nieve" width="50%"><br><em>Marcas de neumáticos en la nieve (pestaña Mundo)</em></td>
  </tr>
</table>

## Inicio rápido

1. Abre el juego y carga el modo Historia.
2. Ejecuta `gta6trainer.exe`. Mantén `gta6trainer.dll` y `gta6trainer-cli.exe` en la misma carpeta.
3. El trainer se inyecta solo en el juego. Para elegir una ventana tú mismo, desactiva la inyección automática en el menú **Opciones**, selecciona la ventana y haz clic en **Inyectar DLL**.
4. En el juego, pulsa **Insert** o **Inicio** (Home) para abrir el menú. Pulsa **Esc** o haz clic en **X** para cerrarlo.
5. Para quitar el trainer sin cerrar el juego, haz clic en **Descargar DLL** o simplemente cierra `gta6trainer.exe`. Al cerrar el loader, el trainer se descarga de todos los juegos en los que se inyectó.

Inyecta en el juego, no en su launcher. Mientras el menú está abierto, el juego deja de leer el teclado y el ratón. El modo nativo experimental de Tequila también funciona, excepto la **Nieve**.

## Avisos del antivirus

Es habitual que los antivirus marquen por error los trainers de juegos (falso positivo), y este no es una excepción. Windows Defender puede llamarlo `Wacatac`, `Bearfoos` o algo parecido. Ocurre porque un trainer inyecta una DLL en otro programa, como hace algún malware, y porque estos archivos no tienen certificado de firma de código. Todo el código fuente está en este repositorio, así que puedes leerlo o compilarlo tú mismo.

1. Descarga el trainer solo desde la [página de versiones](https://github.com/dliedke/gta6trainer/releases) y compara el SHA-256 del ZIP con el de las notas de la versión. Si no coincide, borra el archivo.
2. Crea una carpeta solo para el trainer y excluye únicamente esa carpeta. En PowerShell como administrador, con tu propia ruta:

   ```powershell
   Add-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
   ```

3. Extrae el ZIP en esa carpeta. Si el antivirus ya eliminó algún archivo, extráelo de nuevo.

Defender deja de analizar la carpeta excluida, así que no guardes nada más en ella y nunca desactives el antivirus por completo. Para deshacer la exclusión:

```powershell
Remove-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
```

Si compilas el trainer tú mismo, excluye la carpeta `build` de la misma forma.

## Novedades de este fork

- **Tienda (experimental).** Compra casas, negocios y vehículos con el dinero del juego. Activa **Más ofertas en la app del teléfono** para comprar también en **Vice City Real Estate** desde el móvil del personaje. Las casas y los negocios generan ingresos mientras juegas. **Ir allí** te lleva a cualquier casa o negocio, incluso antes de comprarlo.

- **Sin límite de dinero.** El juego solo te deja llevar 20 000 $, y BuckMe solo admite más según avanza la historia. Activa **Sin límite de dinero (efectivo y BuckMe)** en la pestaña Jugador y cada uno admitirá hasta 999 999 999 $. **Para conservar el dinero después de cargar una partida, añade esta opción a favoritos (☆)**, marca **Activar automáticamente las opciones favoritas al iniciar el trainer** en la pestaña Favoritos y abre el trainer antes de cargar la partida. Si la cargas con la opción desactivada, el juego recorta tu dinero a sus límites.

- **Forma del cuerpo.** En la pestaña Atributos, activa **Cambiar la forma del cuerpo (experimental)** y mueve los controles de **grasa** y **músculo** para hacer a Lucia o a Jason más gordos, más delgados o más musculosos, cada uno por separado. Se ve al instante y nada se guarda en la partida: al desactivarlo vuelve su propio cuerpo. Portado de Kerosene, que se basa en el Modmee Character Editor y en la investigación de KLVS y Z-ROX.

- **Noclip.** Activa **Noclip** en la pestaña Jugador, o asígnale un atajo, para volar a través de todo, a pie o en un vehículo. WASD te mueve hacia donde mira la cámara, Espacio / Ctrl suben y bajan, Mayús rápido, Alt lento. Mando: stick izquierdo, RT / LT suben y bajan, A rápido. Los controles se muestran en la parte inferior de la pantalla mientras vuelas. Justo debajo están **Velocidad del noclip** y **Transparencia del noclip**. Al desactivarlo caes desde donde estés, y nada te daña hasta aterrizar. Portado de [Kerosene](https://github.com/ACDevkit/Kerosene).

- **Nieve.** Activa **Nieve (experimental)** en la pestaña Mundo. Caen copos grandes y suaves, y las calles, los tejados, los coches y las plantas se vuelven blancos en pocos segundos, de día y de noche. Los controles **Cantidad de nieve que cae** y **Nieve en el suelo** ajustan la intensidad. Las personas dejan huellas y los vehículos, marcas de neumáticos, y mientras hay nieve no llueve. Al desactivarla, la nieve se derrite. Es solo un efecto visual: las calles no resbalan, y reduce un poco el rendimiento.

- **Búsqueda.** Escribe en el cuadro **Buscar (Ctrl+F)** de la parte superior del menú para encontrar cualquier opción de cualquier pestaña. Las casillas se activan directamente en los resultados; los demás resultados abren su pestaña y resaltan el control. Haz clic en el cuadro vacío para ver tus búsquedas recientes.

- **Favoritos.** Haz clic en la estrella ☆ junto a una opción para añadirla a favoritos. La pestaña **Favoritos** aparece en cuanto tienes al menos uno.

- **Atajos para opciones.** Haz clic derecho en una opción en cualquier pestaña, o usa **Ajustes > Atajos de opciones**, y pulsa una tecla (también sirven combinaciones con Ctrl, Mayús y Alt). La tecla activa y desactiva esa opción desde el juego, y un mensaje breve en el juego muestra el nuevo estado. Ideal para el **Supersalto** (pestaña Jugador) y la **Munición explosiva** (pestaña Armas), ambos traídos de Kerosene.

- **Teletransporte a contactos.** La sección **Contactos** de la pestaña Mapa tiene un botón para cada uno: **Teletransportarse a Yasmani**, **Tyrone**, **Randy** y **Moses**, con la misma llegada que un punto de ruta en su icono del mapa. Haz clic derecho en un botón para asignarle un atajo, como en las opciones. En una instalación nueva están en **Ctrl+F1** a **Ctrl+F4**, en ese orden.

- **Activar favoritos al iniciar.** En la pestaña Favoritos, marca **Activar automáticamente las opciones favoritas al iniciar el trainer**. Cuando el juego esté listo, tus favoritos se activan uno a uno.

- **Inyección automática.** El loader se inyecta en el juego en cuanto lo encuentra. Espera a que el juego lleve unos 15 segundos en marcha. Si descargas el trainer a mano, no se vuelve a inyectar en la misma ventana del juego.

- **Pausa mientras el menú está abierto.** Activa **Opciones > Pausar el juego (Esc) antes de mostrar el trainer** en el loader. Al abrir el trainer con su tecla, primero se pulsa Esc en el juego, y al cerrar el menú se vuelve a pulsar Esc para reanudarlo. Úsalo solo cuando el juego no esté ya en pausa, o Esc lo reanudará.

- **Mando.** Mantén **RT (R2)** y pulsa **cruceta izquierda** para abrir o cerrar el menú. La cruceta y los dos sticks analógicos recorren el menú (cuanto más inclinas el stick, más rápido), **A (×)** selecciona, **B (○)** vuelve atrás o cierra el menú, **LB / RB (L1 / R1)** cambian de pestaña e **Y (△)** añade o quita de favoritos el elemento resaltado. **X (□)** sobre un vehículo abre sus colores de favorito. En un control deslizante, la cruceta o un stick izquierda / derecha cambia el valor. Puedes desactivar el atajo en **Ajustes**.

- **Actualizaciones automáticas.** Al iniciarse, el loader busca una versión nueva en GitHub, muestra las novedades y pregunta antes de instalarla. Comprueba la descarga, descarga el trainer del juego, reemplaza sus archivos y se reinicia. Puedes desactivarlo con **Opciones > Buscar actualizaciones al iniciar** o comprobar a mano con **Opciones > Buscar actualizaciones ahora**. Una versión rechazada no se vuelve a ofrecer al iniciar.

- **Más idiomas.** Inglés, chino simplificado, alemán, francés, español, italiano, portugués de Brasil, neerlandés, japonés y árabe.

- **Descarga al cerrar.** Cerrar `gta6trainer.exe` descarga el trainer de los juegos en los que se inyectó.

- **Icono del trainer.** Los programas usan el icono de GTA VI con una insignia «T» roja.

- Nuevas teclas del menú: **Insert**/**Home** abren el menú y **End** teletransporta al punto de ruta. Puedes cambiarlas en **Ajustes**.

- Casilla **Modo dios** en la pestaña **Jugador** y **Munición infinita (todas las armas)** en la pestaña **Armas**.

## Funciones

| Pestaña | Destacado |
| --- | --- |
| Tienda | Experimental. Compra propiedades y vehículos aquí o desde la aplicación opcional del móvil. Recoge los ingresos manualmente o cada 5 minutos de juego. Las compras se comparten entre todas tus partidas. |
| Jugador | Modo dios, salud y blindaje, resistencia ilimitada, nivel de búsqueda y nunca buscado, correr rápido, invisibilidad, sin ragdoll, muerte de un disparo, pistola de teletransporte, supersalto, noclip, depósitos bancarios en BuckMe, sin límite de efectivo ni de BuckMe |
| Atributos | Rangos del personaje, forma del cuerpo (grasa y músculo), perfil criminal y puntuación, relación (ambos se pueden bloquear) y dinero |
| Vehículo | Generar entre 329 modelos por categoría, con favoritos y recientes, pintura (color principal y secundario), reparación, reparación y limpieza automáticas, impulso, nitro, neumáticos antibalas, combustible infinito, puertas, luces, velocímetro superpuesto |
| Armas | Obtener y equipar armas, colecciones de armas, recarga de munición, munición infinita y munición explosiva |
| Mapa | Teletransporte al punto de ruta y automático, ubicaciones guardadas, coordenadas, deshacer teletransporte |
| Mundo | Hora y clima, nieve experimental (copos suaves que dejan las calles blancas, efecto visual), velocidad del juego (0.1x-2x), densidad de tráfico y peatones, apagón, acciones en la zona cercana |
| Scripts | Tus propias pestañas y automatizaciones en Lua |
| Ajustes | Idioma, teclas del menú, tecla del punto de ruta y atajos de opciones |

La interfaz está disponible en inglés, chino simplificado, alemán, francés, español, italiano, portugués de Brasil, neerlandés, japonés y árabe. Por defecto sigue el idioma de visualización de Windows y, si no está disponible, usa inglés. Para elegir otro, usa **Idioma** en el loader. Tu elección, tus favoritos y tus ajustes se guardan para tu cuenta de Windows.

## Scripts de Lua

Coloca archivos `.lua` en `%LOCALAPPDATA%\gta6master\scripts` y haz clic en **Recargar scripts** en la pestaña **Scripts**. Los scripts pueden añadir pestañas, activar opciones del trainer, llamar a Natives del juego y leer memoria. Consulta la [referencia de Lua](lua-scripting.md) (en inglés) y los [ejemplos](../examples/).

## Línea de comandos

```powershell
.\gta6trainer-cli.exe list
.\gta6trainer-cli.exe attach <PID>
.\gta6trainer-cli.exe detach <PID>
```

## Solución de problemas

- Los registros están en `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. La pestaña **Registros** muestra los últimos mensajes.
- Si las opciones siguen en gris, el juego aún está cargando. Espera un momento. El trainer sigue reintentando durante unos minutos tras la inyección.
- Muchas funciones no se han probado a fondo en el juego. Informa de cualquier cosa que no funcione bien.

## Compilación

Necesitas Visual Studio con la carga de trabajo «Desarrollo para el escritorio con C++» y CMake 3.24 o posterior.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Los programas se generan en `build\bin\Release`. GitHub Actions también genera un ZIP de Release en cada push a `main`.

## Créditos

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)**, de oakboat y colaboradores, es el trainer original. Casi todo lo que hay aquí viene de ese proyecto. Dale una estrella y apóyalo.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** y **[Lua](https://www.lua.org/)** se usan bajo sus propias licencias, que se incluyen en el ZIP de la release.
- Las direcciones de algunas casas y negocios de la tienda se basan en los datos de lugares de **[gtadb.org](https://map.gtadb.org)** y sus colaboradores ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), movidas a la calle de enfrente) y en **[GTAVIMap](https://jeanropke.github.io/GTAVIMap/)**, de jeanropke.

## Consejo: el final feliz

GTA VI tiene un final feliz, **Two Years Later** (Dos años después), en el que Jason y Lucia sobreviven y siguen juntos con su hijo. Abajo hay spoilers del final de la historia.

<details>
<summary>Cómo conseguir el final <b>Two Years Later</b></summary>

**1. Antes de la última misión**

| Requisito | Necesario | En el trainer |
| --- | --- | --- |
| Relación | 🔥 Nivel máximo (4/4) | Pestaña **Atributos**: pon **Puntos de relación** en 100, pulsa **Aplicar relación** y activa **Bloquear la relación** |
| Perfil criminal de Jason | Profesional | Pestaña **Atributos**: elige **Profesional** en **Perfil de Jason** y activa **Bloquear el perfil de Jason** |
| Perfil criminal de Lucia | Profesional | Pestaña **Atributos**: elige **Profesional** en **Perfil de Lucia** y activa **Bloquear el perfil de Lucia** |
| Ahorro familiar en BuckMe | 2.000.000 $ | Pestaña **Jugador**, **BuckMe (banco)**: deposita el dinero y luego pásalo al ahorro familiar en el juego |

El dinero tiene que estar en el ahorro familiar. El dinero de las cuentas personales no cuenta.

**2. Decisiones en la misión final**

1. Dispara a Méndez y rechaza su trato.
2. En el puente, elige **Swim for It** (Huir nadando).
3. Cuando aparezca **Exit** (Salir), baja del coche con Lucia antes de que se acabe el tiempo.
4. Jason tiene que salir desarmado.

**3. ¿Qué pasa en el final feliz?**

Jason es arrestado y Lucia logra escapar. Dos años después, usa el dinero para conseguir su libertad y los dos se van juntos con su hijo.

Si ya terminaste la historia, no hace falta empezar de nuevo. Después de los créditos todavía puedes mejorar los perfiles criminales y ahorrar dinero. Pero el nivel de relación queda fijo, así que puede que necesites una partida guardada anterior.

</details>
