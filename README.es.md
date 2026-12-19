# 32to64 by DSK

[English](README.md) · **Español**

**Plugin VST3 y aplicación independiente para Windows** que permite a cualquier DAW de 64 bits tocar **instrumentos VST de 32 y 64 bits**.
Cada instrumento se ejecuta en un proceso externo: si un plugin se cuelga o se cae, tu DAW sigue funcionando.

![Ventana principal](docs/screenshots/main.png)

Un instrumento VST2 de 32 bits (Synth1) funcionando dentro de 32to64:

![VST2 32-bit](docs/screenshots/vst2_32bit.png)

## 32to64 FX by DSK (efectos)
Un segundo plugin VST3, **32to64 FX by DSK**, hace lo mismo con los **efectos**: lo insertas en una pista y el audio pasa por cualquier efecto VST2/VST3 de 32 o 64 bits que se ejecuta en el proceso externo. Aquí, un iZotope Vinyl de 32 bits dentro de un host de 64 bits:

![32to64 FX](docs/screenshots/fx.png)

- Entrada y salida estéreo (o mono), latencia informada al DAW, colas sin cortar (reverbs), **bypass** (mantiene la latencia, así el A/B es exacto), **medidores IN/OUT**, mando de **Mix** (seco/húmedo) y **ganancia de salida**.
- Si el efecto no carga o se cae, la pista sigue sonando sin procesar: nunca se queda muda.
- Lista de efectos propia (escaneo, favoritos, filtros, presets, mapeo de CC MIDI, grabación de la salida procesada). Sin sidechain y sin standalone en esta versión.

**Cómo funciona:** añades un solo plugin (32to64) a tu DAW y eliges cualquier instrumento de su lista con buscador - de 32 o 64 bits, VST2 o VST3 - y se carga al momento. Sin crear una copia puenteada por cada instrumento, sin archivos extra y sin reescanear nada en tu DAW.

## Características
- Abre un `.vst3` o un `.dll` VST2 desde el menú o arrastrándolo; detecta 32/64 bits automáticamente por la cabecera del archivo.
- Salida de audio, entrada MIDI, todos los parámetros expuestos al DAW (hasta 512), estado guardado en el proyecto del DAW y latencia informada.
- Interfaz del plugin incrustada (redimensionable) o en una **ventana separada**.
- Gestor de carpetas con escaneo **a demanda**, lista de instrumentos con buscador, y confirmación siempre al eliminar.
- **Teclado en pantalla** que siempre se ajusta al ancho, modo **mantener teclas**, teclado del PC (con cualquier foco en el standalone) y controlador MIDI automático.
- **Grabación** (WAV 24 bits o MP3) solo del instrumento, con reproducción y exportación. **Metrónomo** (tempo, compás, cuenta previa, sincronía con el DAW) que nunca se cuela en las grabaciones.
- Español / inglés (automático o **Ver ▸ Idioma**), tema claro/oscuro, manual ilustrado integrado (**Ayuda**).
- **Portable**: los procesos auxiliares de 32/64 bits van dentro del plugin y del standalone y se extraen solos si faltan.
- **Selector de presets** del instrumento cargado (aunque el plugin no tenga el suyo); el preset elegido se guarda en el proyecto del DAW.
- **Hasta 8 salidas estéreo** (VST3): estéreo por defecto, activa más desde tu DAW.
- **Favoritos, filtros (32/64 bits, VST2/VST3) y ocultar duplicados** en la lista de instrumentos.
- **Asignación de CC MIDI**: modo aprender y lista de los parámetros del instrumento.
- **Aviso de actualizaciones**: consulta GitHub como mucho una vez al día (petición anónima; se desactiva en Ayuda).
- El standalone recuerda si se cerró maximizado y adapta su ventana a cada instrumento.
- **Buscador y favoritos de presets** en el selector, y **Program Change** por MIDI (con selección de banco para más de 128 presets).
- **Ruedas de pitch y modulación** y **pedal de sustain** en pantalla, botón de **Pánico** real, **filtro MIDI** (transposición, rango de teclas, curva de velocidad) y control de **ganancia de salida**.
- **Reinicio automático** del proceso externo tras una caída (como mucho 3 por minuto, con la causa si Windows la da) y botón **Localizar…** si el plugin de un proyecto cambió de sitio.
- Si el proceso externo se cuelga: silencio y aviso, nunca se cae el DAW.

Manual integrado (menú Ayuda):

![Manual](docs/screenshots/help.png)

## Descarga
Mira [Releases](https://github.com/dskmusic/32to64-by-DSK/releases/latest) (siempre la última versión): instalador o ZIP portable (los dos VST3 + standalone).
El instalador deja los VST3 (`32to64.vst3` y `32to64 FX.vst3`) en `C:\Program Files\Common Files\VST3` y el standalone en `C:\Program Files\DSK\32to64`.

## Compilar
Visual Studio 2022 (C++ x64 + x86), CMake, Inno Setup 6 y [JUCE 9.0.7](https://github.com/juce-framework/JUCE) en `external/JUCE`:

```powershell
git clone --depth 1 --branch 9.0.7 https://github.com/juce-framework/JUCE.git external/JUCE
./build.ps1        # resultado en dist/
```

GitHub Actions compila y publica las releases automáticamente al subir una etiqueta de versión (ver [docs/RELEASING.md](docs/RELEASING.md)).

## Estado / pendiente
- Los instrumentos y efectos VST2 (`.dll`) de 32 y 64 bits se cargan con un alojamiento propio mínimo (sin SDK de Steinberg). Los efectos usan el plugin aparte **32to64 FX by DSK**.
- Solo Windows por ahora; el código específico de plataforma está aislado para un futuro port a macOS/Linux.

## Licencia
AGPL-3.0 (ver [LICENSE](LICENSE)); usa [JUCE](https://juce.com) (AGPLv3 / comercial). © DSK Music.
