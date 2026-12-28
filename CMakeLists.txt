cmake_minimum_required(VERSION 3.22)

# Mac: binario universal (Intel + Apple Silicon), macOS 11 o superior.
# Tiene que ir antes de project() para que el compilador lo tenga en cuenta.
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

project(BeatShuffler VERSION 0.22.0 LANGUAGES C CXX)      # 0.<ronda>.0

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Runtime estatico en Windows: el .vst3 no depende de las DLL de Visual C++.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")


# Otra copia de JUCE sin tocar esta: -DBEATSHUFFLER_JUCE=<carpeta> (para comparar versiones con GoldenCheck)
set(BEATSHUFFLER_JUCE "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE" CACHE PATH "Carpeta de JUCE")
add_subdirectory("${BEATSHUFFLER_JUCE}" "${CMAKE_CURRENT_BINARY_DIR}/external/JUCE")
# CLAP: JUCE no lo trae. El adaptador de la comunidad (free-audio/clap-juce-extensions 6bde108, con
# clap 29ffcc2 y clap-helpers a61bcdf, MIT), el mismo de Reanima y apeSCape.
add_subdirectory(external/clap-juce-extensions EXCLUDE_FROM_ALL)

# Los textos en espanol van en UTF-8
if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()

add_compile_definitions(BEATSHUFFLER_VERSION="${PROJECT_VERSION}")     # la que se lee en la cabecera

juce_add_plugin(BeatShuffler
    COMPANY_NAME "Blackpanda"
    BUNDLE_ID "com.blackpanda.beatshuffler"
    PLUGIN_MANUFACTURER_CODE Btsf
    PLUGIN_CODE Bsh1
    FORMATS VST3 AU Standalone
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/tools/instalador/icono.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "BeatShuffler graba la bateria que entra por tu tarjeta de sonido."
    PRODUCT_NAME "BeatShuffler"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES Fx
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD FALSE)

# Motor (sin interfaz): tambien lo usan las pruebas.
set(BEATSHUFFLER_ENGINE_SOURCES
    Source/dsp/SyncRecorder.cpp
    Source/dsp/OnsetDetector.cpp
    Source/dsp/HitClassifier.cpp
    Source/dsp/NeuralClassifier.cpp
    Source/dsp/OnsetNet.cpp
    Source/dsp/HitListener.cpp
    Source/dsp/UserLearning.cpp
    Source/dsp/ReferenceLibrary.cpp
    Source/dsp/StemSeparator.cpp
    Source/dsp/AudioFileLoader.cpp
    Source/dsp/AddedKit.cpp
    Source/dsp/CoincidenceRepair.cpp
    Source/dsp/DemucsNet.cpp
    Source/dsp/RoformerNet.cpp
    Source/dsp/LayerSeparator.cpp
    Source/dsp/ContinuousSeparator.cpp
    Source/dsp/TailCleaner.cpp
    Source/dsp/DrumAnalyzer.cpp
    Source/dsp/PatternPlayer.cpp
    Source/model/SessionState.cpp
    Source/model/Pattern.cpp
    Source/gen/Styles.cpp
    Source/gen/GrooveLibrary.cpp
    Source/gen/FillMotifs.cpp
    Source/gen/PatternGenerator.cpp
    Source/export/Exporter.cpp)

set(BEATSHUFFLER_UI_SOURCES
    Source/PluginProcessor.cpp
    Source/link/MasterLink.cpp      # copia de MasterLink/receptor
    Source/link/LiveClips.cpp
    Source/PluginEditor.cpp
    Source/ui/BeatShufflerLookAndFeel.cpp
    Source/ui/RecordButton.cpp
    Source/ui/IconButton.cpp
    Source/ui/PeakCache.cpp
    Source/ui/WaveformView.cpp
    Source/ui/PatternView.cpp
    Source/ui/ClassLegend.cpp
    Source/ui/DiceButton.cpp
    Source/ui/CandidatesBar.cpp
    Source/ui/DragChip.cpp
    Source/ui/MainView.cpp
    Source/ui/UserSettings.cpp
    Source/ui/LevelMeter.cpp
    Source/ui/Guide.cpp
    Source/ui/EditorHelp.cpp
    Source/ui/Logo.cpp)

target_sources(BeatShuffler PRIVATE ${BEATSHUFFLER_UI_SOURCES} ${BEATSHUFFLER_ENGINE_SOURCES})

# El programa suelto, con su propio archivo de sesion
target_sources(BeatShuffler_Standalone PRIVATE Source/StandaloneApp.cpp)
target_compile_definitions(BeatShuffler_Standalone PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)
target_include_directories(BeatShuffler_Standalone PRIVATE Source)
target_include_directories(BeatShuffler PRIVATE Source)

target_compile_definitions(BeatShuffler PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_FLAC=1)

target_link_libraries(BeatShuffler
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

clap_juce_extensions_plugin(TARGET BeatShuffler
    CLAP_ID "com.blackpanda.beatshuffler"
    CLAP_FEATURES audio-effect drum sampler stereo)

# Recursos que van dentro del plugin (Contents/Resources): las dos redes de separacion HQ,
# los toms sampleados, la biblioteca de referencias de la IA y los manuales.
set(BEATSHUFFLER_RESOURCES)
foreach(res htdemucs_drums.bsnn HTDEMUCS_DRUMS_LICENSE.txt roformer_drums.bsnn ROFORMER_DRUMS_LICENSE.txt adtof_drums.bsnn ADTOF_LICENSE.txt references.bsref tom_samples.flac TOM_SAMPLES_LICENSE.txt perc_machine.flac perc_acoustic.flac)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/models/${res}")
        list(APPEND BEATSHUFFLER_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/models/${res}")
    endif()
endforeach()
# Los manuales que abre el boton ? (docs/manual/construir.py)
foreach(guide BeatShuffler-Guia-rapida.pdf BeatShuffler-Guia-completa.pdf)
    list(APPEND BEATSHUFFLER_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/docs/manual/${guide}")
endforeach()

if(BEATSHUFFLER_RESOURCES)
    foreach(fmt VST3 AU CLAP Standalone)
        if(TARGET BeatShuffler_${fmt})
            set(resources_dir "$<TARGET_FILE_DIR:BeatShuffler_${fmt}>/../Resources")
            if(fmt MATCHES "CLAP|Standalone" AND NOT APPLE)
                # En Windows un .clap y el programa son archivos sueltos: sus recursos van en una carpeta al lado
                set(resources_dir "$<TARGET_FILE_DIR:BeatShuffler_${fmt}>/BeatShuffler.resources")
            endif()
            add_custom_command(TARGET BeatShuffler_${fmt} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${resources_dir}"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${BEATSHUFFLER_RESOURCES} "${resources_dir}/")
            # Mac: el paquete ha cambiado, hay que volver a firmarlo (firma ad-hoc)
            if(APPLE)
                add_custom_command(TARGET BeatShuffler_${fmt} POST_BUILD
                    COMMAND codesign --force --deep --sign - "$<TARGET_FILE_DIR:BeatShuffler_${fmt}>/../..")
            endif()
        endif()
    endforeach()
endif()

# --- Prueba del motor (sin DAW) ------------------------------------------------
option(BEATSHUFFLER_BUILD_TESTS "Compilar las pruebas y las herramientas" ON)

if(BEATSHUFFLER_BUILD_TESTS)
    # beatshuffler_tool(Nombre fuentes... [ENGINE] [UI] [DEFINES ...]): programa de consola.
    # ENGINE anade el motor; UI, ademas, el procesador y la interfaz.
    function(beatshuffler_tool name)
        cmake_parse_arguments(TOOL "ENGINE;UI" "" "DEFINES" ${ARGN})
        juce_add_console_app(${name} PRODUCT_NAME "${name}")
        target_sources(${name} PRIVATE ${TOOL_UNPARSED_ARGUMENTS})
        if(TOOL_ENGINE OR TOOL_UI)
            target_sources(${name} PRIVATE ${BEATSHUFFLER_ENGINE_SOURCES})
        endif()
        if(TOOL_UI)
            target_sources(${name} PRIVATE ${BEATSHUFFLER_UI_SOURCES})
            target_compile_definitions(${name} PRIVATE JucePlugin_Name="BeatShuffler" MASTERLINK_FIRST_PORT=47900 JUCE_MODAL_LOOPS_PERMITTED=1)
        endif()
        target_include_directories(${name} PRIVATE Source)
        target_compile_definitions(${name} PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1 ${TOOL_DEFINES})
        target_link_libraries(${name}
            PRIVATE
                juce::juce_audio_utils
                juce::juce_audio_formats
                juce::juce_dsp
            PUBLIC
                juce::juce_recommended_config_flags
                juce::juce_recommended_warning_flags)
    endfunction()

    # Pruebas: se pasan todas antes de dar una version por buena
    beatshuffler_tool(BeatShufflerTests tests/EngineTest.cpp ENGINE)        # motor sin DAW
    beatshuffler_tool(BeatShufflerHqCheck tests/HqCheck.cpp ENGINE)         # HQ: frecuencias, casos limite, CPU, memoria
    beatshuffler_tool(BeatShufflerDropCheck tests/DropCheck.cpp ENGINE      # clips soltados en la ventana
        DEFINES BEATSHUFFLER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/datos")
    beatshuffler_tool(BeatShufflerCancelCheck tests/CancelCheck.cpp ENGINE) # un analisis se puede dejar a medias enseguida
    beatshuffler_tool(BeatShufflerUICheck tests/UICheck.cpp UI)             # sesion simulada y capturas PNG
    if(MSVC)
        # Con nombres de funcion (.pdb): si la prueba se cuelga, la pila dice donde. No cambia el codigo.
        target_link_options(BeatShufflerUICheck PRIVATE /DEBUG /OPT:REF /OPT:ICF)
    endif()
    if(WIN32)
        beatshuffler_tool(BeatShufflerAudioCheck tests/AudioCheck.cpp UI)   # latencia, fase, estereo y rendimiento
        beatshuffler_tool(BeatShufflerClapCheck tests/ClapCheck.cpp)        # host minimo: graba, analiza y suena con el .clap
        target_link_libraries(BeatShufflerClapCheck PRIVATE clap-core)
    endif()
    beatshuffler_tool(BeatShufflerGoldenCheck tests/GoldenCheck.cpp ENGINE) # huella exacta: una limpieza no puede cambiarla
    beatshuffler_tool(BeatShufflerLoadCheck tests/PluginLoadCheck.cpp DEFINES JUCE_PLUGINHOST_VST3=1)   # host minimo: carga el .vst3
    beatshuffler_tool(BeatShufflerDemucsCheck tests/DemucsCheck.cpp Source/dsp/DemucsNet.cpp)           # la red en C++ frente a PyTorch
    beatshuffler_tool(BeatShufflerRoformerCheck tests/RoformerCheck.cpp ENGINE)             # la red grande frente a PyTorch
    beatshuffler_tool(BeatShufflerHitListenerCheck tests/HitListenerCheck.cpp ENGINE)       # ADTOF en C++ frente a PyTorch

    # Las redes, junto a la prueba que las usa: sin ellas el plugin analiza en FAST y con un solo oido
    foreach(tool BeatShufflerTests BeatShufflerHitListenerCheck)
        add_custom_command(TARGET ${tool} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/models/adtof_drums.bsnn" "$<TARGET_FILE_DIR:${tool}>/")
    endforeach()
    foreach(tool BeatShufflerHqCheck BeatShufflerAudioCheck BeatShufflerUICheck BeatShufflerCancelCheck BeatShufflerGoldenCheck BeatShufflerRoformerCheck)
        if(TARGET ${tool} AND BEATSHUFFLER_RESOURCES)
            add_custom_command(TARGET ${tool} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${BEATSHUFFLER_RESOURCES} "$<TARGET_FILE_DIR:${tool}>/")
        endif()
    endforeach()

    # Medidas de calidad
    beatshuffler_tool(BeatShufflerBench tests/ClassifierBench.cpp ENGINE)   # clasificador con golpes sinteticos
    beatshuffler_tool(BeatShufflerValidate tests/AiValidation.cpp ENGINE)   # IA con maquinas no vistas al entrenar
    beatshuffler_tool(BeatShufflerAudit tests/Audit.cpp ENGINE)             # deteccion, recorte, fundidos, diversidad del dado
    beatshuffler_tool(BeatShufflerLoopTrace tests/LoopTrace.cpp ENGINE)     # un loop real, golpe a golpe
    beatshuffler_tool(BeatShufflerStemEval tests/StemEval.cpp ENGINE)       # stems frente a sus pistas reales
    beatshuffler_tool(BeatShufflerGmdEval tests/GmdEval.cpp ENGINE)         # deteccion con el Groove MIDI Dataset
    beatshuffler_tool(BeatShufflerCoincideEval tests/CoincideEval.cpp ENGINE)   # golpes que suenan a la vez
    beatshuffler_tool(BeatShufflerTailCheck tests/TailCheck.cpp ENGINE)     # lo que suena en la cola de un golpe y no es suyo
    beatshuffler_tool(BeatShufflerFillDump tests/FillDump.cpp ENGINE)       # fills de un genero, nota a nota

    # Generadores de datos del plugin
    beatshuffler_tool(BeatShufflerTrain tools/TrainClassifier.cpp ENGINE)   # Source/dsp/ClassifierModel.inc
    beatshuffler_tool(BeatShufflerTrainDetector tools/TrainDetector.cpp Source/dsp/OnsetNet.cpp)   # Source/dsp/OnsetNetModel.inc
    if(MSVC)
        # Solo el entrenador (corre en esta maquina): vectorizado. El plugin no cambia.
        target_compile_options(BeatShufflerTrainDetector PRIVATE /fp:fast /arch:AVX2)
    endif()
    beatshuffler_tool(BeatShufflerFillCorpus tools/FillCorpus.cpp)          # Source/gen/FillMotifs.inc
    beatshuffler_tool(BeatShufflerMidiScan tools/MidiScan.cpp)              # indice de una biblioteca de MIDI
endif()
