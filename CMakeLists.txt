cmake_minimum_required(VERSION 3.22)
project(ThirtyTwoToSixtyFour VERSION 1.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ponytail: Windows-only for now. Mac/Linux: add branches here later (Ipc.h, HWNDComponent, registro).
if(NOT WIN32)
    message(FATAL_ERROR "32to64 solo soporta Windows por ahora")
endif()

add_subdirectory(external/JUCE)

set(S2T_COMMON_DEFS
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0          # VST2 necesita el SDK de Steinberg: pendiente de decisión
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_USE_MP3AUDIOFORMAT=1)

# --- Proceso externo que carga el plugin real: 32to64Host64.exe (x64) / 32to64Host32.exe (Win32) ---
# Plugin VST2 de prueba (64 y 32 bits) para tests del alojamiento VST2
add_library(vst2_test_synth SHARED tests/vst2_test_synth.cpp)
set_target_properties(vst2_test_synth PROPERTIES PREFIX "")
add_library(vst2_test_fx SHARED tests/vst2_test_fx.cpp)
set_target_properties(vst2_test_fx PROPERTIES PREFIX "")

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(S2T_HOST_NAME "32to64Host64")
else()
    set(S2T_HOST_NAME "32to64Host32")
endif()

juce_add_gui_app(S2T_Host
    PRODUCT_NAME "${S2T_HOST_NAME}"
    COMPANY_NAME "DSK"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon.png")
target_sources(S2T_Host PRIVATE Source/HostMain.cpp)
target_compile_definitions(S2T_Host PRIVATE ${S2T_COMMON_DEFS})
target_include_directories(S2T_Host PRIVATE Source)
target_link_libraries(S2T_Host PRIVATE juce::juce_audio_utils juce::juce_audio_processors
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# --- VST3 + Standalone: siempre 64 bits (un configure Win32 solo compila el host de 32 bits) ---
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_executable(pe_check tests/pe_check.cpp)
    target_include_directories(pe_check PRIVATE Source)

    # Los hosts (32to64Host64/32.exe) se incrustan si ya están en Resources/hosts (los copia build.ps1 tras compilarlos):
    # así el standalone / el VST3 son de UN solo archivo y se extraen solos si no se encuentran.
    set(S2T_DATA_FILES Resources/icon.png Resources/banner.jpg)
    if(EXISTS ${CMAKE_SOURCE_DIR}/Resources/hosts/32to64Host64.exe AND EXISTS ${CMAKE_SOURCE_DIR}/Resources/hosts/32to64Host32.exe)
        list(APPEND S2T_DATA_FILES Resources/hosts/32to64Host64.exe Resources/hosts/32to64Host32.exe)
        set(S2T_EMBED_HOSTS ON)
    endif()
    juce_add_binary_data(S2TData SOURCES ${S2T_DATA_FILES})

    juce_add_plugin(S2T
        PRODUCT_NAME "32to64"
        PLUGIN_NAME "32to64 by DSK"   # nombre que muestra el DAW; el UID (Dsk0+S2T6, CAN_REPLACE_VST2=0) no depende del nombre; el archivo sigue siendo 32to64.vst3
        COMPANY_NAME "DSK"
        PLUGIN_MANUFACTURER_CODE Dsk0
        PLUGIN_CODE S2T6
        FORMATS VST3 Standalone
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        VST3_CATEGORIES Instrument Synth
        COPY_PLUGIN_AFTER_BUILD FALSE
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon.png")

    target_sources(S2T PRIVATE
        Source/InnerHost.cpp
        Source/Config.cpp
        Source/Dialogs.cpp
        Source/Recorder.cpp
        Source/Lang.cpp
        Source/Mp3Encoder.cpp
        Source/RecordingsDialog.cpp Source/MidiMapDialog.cpp Source/MidiFilterDialog.cpp Source/UpdateCheck.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp)
    target_compile_definitions(S2T PUBLIC ${S2T_COMMON_DEFS} JUCE_STRICT_REFCOUNTEDPOINTER=1)
    target_include_directories(S2T PRIVATE Source)
    if(S2T_EMBED_HOSTS)
        target_compile_definitions(S2T PRIVATE S2T_EMBEDDED_HOSTS=1)
    endif()
    target_link_libraries(S2T PRIVATE S2TData juce::juce_audio_utils juce::juce_audio_processors
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

    # Standalone propio: abre automáticamente los dispositivos MIDI (controlador externo) y pone el icono.
    target_sources(S2T_Standalone PRIVATE Source/StandaloneApp.cpp)
    target_compile_definitions(S2T_Standalone PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)
    target_link_libraries(S2T_Standalone PRIVATE S2TData)

    # --- "32to64 FX by DSK": mismo código en modo efecto (S2T_FX). Solo VST3; categoría Fx; CID propio (PLUGIN_CODE distinto) ---
    juce_add_plugin(S2T_FX
        PRODUCT_NAME "32to64 FX"
        PLUGIN_NAME "32to64 FX by DSK"
        COMPANY_NAME "DSK"
        PLUGIN_MANUFACTURER_CODE Dsk0
        PLUGIN_CODE S2TF
        FORMATS VST3
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        VST3_CATEGORIES Fx
        COPY_PLUGIN_AFTER_BUILD FALSE
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon.png")
    target_sources(S2T_FX PRIVATE
        Source/InnerHost.cpp Source/Config.cpp Source/Dialogs.cpp Source/Recorder.cpp Source/Lang.cpp Source/Mp3Encoder.cpp
        Source/RecordingsDialog.cpp Source/MidiMapDialog.cpp Source/MidiFilterDialog.cpp Source/UpdateCheck.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(S2T_FX PUBLIC ${S2T_COMMON_DEFS} S2T_FX=1 JUCE_STRICT_REFCOUNTEDPOINTER=1)
    target_include_directories(S2T_FX PRIVATE Source)
    if(S2T_EMBED_HOSTS)
        target_compile_definitions(S2T_FX PRIVATE S2T_EMBEDDED_HOSTS=1)
    endif()
    target_link_libraries(S2T_FX PRIVATE S2TData juce::juce_audio_utils juce::juce_audio_processors
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

    # Efecto VST3 de prueba (solo tests): cubre la ruta VST3 de los efectos
    juce_add_plugin(S2T_TestFxVst3 PRODUCT_NAME "S2T Test VST3 FX" COMPANY_NAME "DSK" PLUGIN_MANUFACTURER_CODE Dsk0 PLUGIN_CODE TsFx
        FORMATS VST3 IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE VST3_CATEGORIES Fx COPY_PLUGIN_AFTER_BUILD FALSE)
    target_sources(S2T_TestFxVst3 PRIVATE tests/vst3_test_fx.cpp)
    target_compile_definitions(S2T_TestFxVst3 PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(S2T_TestFxVst3 PRIVATE juce::juce_audio_processors PUBLIC juce::juce_recommended_config_flags)

    # Test de integración con IPC (carga un VST3 real; ver tests/host_test.cpp)
    juce_add_console_app(host_test PRODUCT_NAME "host_test")
    target_sources(host_test PRIVATE tests/host_test.cpp Source/InnerHost.cpp Source/Config.cpp Source/Recorder.cpp Source/Mp3Encoder.cpp Source/Lang.cpp Source/UpdateCheck.cpp)
    target_include_directories(host_test PRIVATE Source)
    target_compile_definitions(host_test PRIVATE ${S2T_COMMON_DEFS} JUCE_USE_WINRT_MIDI=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(host_test PRIVATE juce::juce_audio_utils juce::juce_audio_processors
        juce::juce_recommended_config_flags)
    add_dependencies(host_test S2T_Host)
endif()
