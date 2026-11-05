cmake_minimum_required(VERSION 3.22)

# Mac: binario universal (Intel + Apple Silicon), macOS 11 o superior.
# Tiene que ir antes de project() para que el compilador lo tenga en cuenta.
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

project(BeatShuffler VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Runtime estatico en Windows: el .vst3 no depende de las DLL de Visual C++.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")


add_subdirectory(external/JUCE)

juce_add_plugin(BeatShuffler
    COMPANY_NAME "BeatShuffler"
    BUNDLE_ID "com.beatshuffler.beatshuffler"
    PLUGIN_MANUFACTURER_CODE Btsf
    PLUGIN_CODE Bsh1
    FORMATS VST3 AU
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
    Source/dsp/UserLearning.cpp
    Source/dsp/ReferenceLibrary.cpp
    Source/dsp/StemSeparator.cpp
    Source/dsp/AudioFileLoader.cpp
    Source/dsp/TomKit.cpp
    Source/dsp/CoincidenceRepair.cpp
    Source/dsp/DemucsNet.cpp
    Source/dsp/LayerSeparator.cpp
    Source/dsp/ContinuousSeparator.cpp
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
    Source/ui/QuickGuide.cpp
    Source/ui/Logo.cpp)

target_sources(BeatShuffler PRIVATE ${BEATSHUFFLER_UI_SOURCES} ${BEATSHUFFLER_ENGINE_SOURCES})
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

# Recursos que van dentro del plugin (Contents/Resources): nuestra red de separacion HQ,
# los toms sampleados y la biblioteca de referencias de la IA.
set(BEATSHUFFLER_RESOURCES)
foreach(res htdemucs_drums.bsnn HTDEMUCS_DRUMS_LICENSE.txt references.bsref tom_samples.flac TOM_SAMPLES_LICENSE.txt)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/models/${res}")
        list(APPEND BEATSHUFFLER_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/models/${res}")
    endif()
endforeach()

if(BEATSHUFFLER_RESOURCES)
    foreach(fmt VST3 AU)
        if(TARGET BeatShuffler_${fmt})
            add_custom_command(TARGET BeatShuffler_${fmt} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:BeatShuffler_${fmt}>/../Resources"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${BEATSHUFFLER_RESOURCES} "$<TARGET_FILE_DIR:BeatShuffler_${fmt}>/../Resources/")
            # Mac: el paquete ha cambiado, hay que volver a firmarlo (firma ad-hoc)
            if(APPLE)
                add_custom_command(TARGET BeatShuffler_${fmt} POST_BUILD
                    COMMAND codesign --force --deep --sign - "$<TARGET_FILE_DIR:BeatShuffler_${fmt}>/../..")
            endif()
        endif()
    endforeach()
endif()

# --- Prueba del motor (sin DAW) ------------------------------------------------
option(BEATSHUFFLER_BUILD_TESTS "Compilar la prueba del motor" ON)

if(BEATSHUFFLER_BUILD_TESTS)
    juce_add_console_app(BeatShufflerTests PRODUCT_NAME "BeatShufflerTests")
    target_sources(BeatShufflerTests PRIVATE tests/EngineTest.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerTests PRIVATE Source)
    target_compile_definitions(BeatShufflerTests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerTests
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)

    # Banco de prueba del clasificador (variantes sinteticas aisladas y en loops).
    juce_add_console_app(BeatShufflerBench PRODUCT_NAME "BeatShufflerBench")
    target_sources(BeatShufflerBench PRIVATE tests/ClassifierBench.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerBench PRIVATE Source)
    target_compile_definitions(BeatShufflerBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerBench
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Entrenador de la red del clasificador (genera Source/dsp/ClassifierModel.inc).
    juce_add_console_app(BeatShufflerTrain PRODUCT_NAME "BeatShufflerTrain")
    target_sources(BeatShufflerTrain PRIVATE tools/TrainClassifier.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerTrain PRIVATE Source)
    target_compile_definitions(BeatShufflerTrain PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerTrain
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Validacion de extremo a extremo de la IA con maquinas no vistas al entrenar.
    juce_add_console_app(BeatShufflerValidate PRODUCT_NAME "BeatShufflerValidate")
    target_sources(BeatShufflerValidate PRIVATE tests/AiValidation.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerValidate PRIVATE Source)
    target_compile_definitions(BeatShufflerValidate PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerValidate
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Entrenador del detector de golpes por instrumento (genera Source/dsp/OnsetNetModel.inc).
    juce_add_console_app(BeatShufflerTrainDetector PRODUCT_NAME "BeatShufflerTrainDetector")
    target_sources(BeatShufflerTrainDetector PRIVATE tools/TrainDetector.cpp Source/dsp/OnsetNet.cpp)
    target_include_directories(BeatShufflerTrainDetector PRIVATE Source)
    target_compile_definitions(BeatShufflerTrainDetector PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    if(MSVC)
        # Solo el entrenador (corre en esta maquina): vectorizado. El plugin no cambia.
        target_compile_options(BeatShufflerTrainDetector PRIVATE /fp:fast /arch:AVX2)
    endif()
    target_link_libraries(BeatShufflerTrainDetector
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
        PUBLIC
            juce::juce_recommended_config_flags)

    # Biblioteca de fills reales (Groove MIDI Dataset) -> Source/gen/FillMotifs.inc
    juce_add_console_app(BeatShufflerFillCorpus PRODUCT_NAME "BeatShufflerFillCorpus")
    target_sources(BeatShufflerFillCorpus PRIVATE tools/FillCorpus.cpp)
    target_compile_definitions(BeatShufflerFillCorpus PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(BeatShufflerFillCorpus
        PRIVATE
            juce::juce_audio_basics
        PUBLIC
            juce::juce_recommended_config_flags)

    # Indice de una biblioteca de MIDI de bateria (formato, tempo, compas, mapa de notas).
    juce_add_console_app(BeatShufflerMidiScan PRODUCT_NAME "BeatShufflerMidiScan")
    target_sources(BeatShufflerMidiScan PRIVATE tools/MidiScan.cpp)
    target_compile_definitions(BeatShufflerMidiScan PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(BeatShufflerMidiScan
        PRIVATE
            juce::juce_audio_basics
        PUBLIC
            juce::juce_recommended_config_flags)

    # Auditoria medible: deteccion por escenarios, recorte y fundidos, diversidad del dado.
    juce_add_console_app(BeatShufflerAudit PRODUCT_NAME "BeatShufflerAudit")
    target_sources(BeatShufflerAudit PRIVATE tests/Audit.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerAudit PRIVATE Source)
    target_compile_definitions(BeatShufflerAudit PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerAudit
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Examina un loop real golpe a golpe (carriles exportados frente a las pistas de la red).
    juce_add_console_app(BeatShufflerLoopTrace PRODUCT_NAME "BeatShufflerLoopTrace")
    target_sources(BeatShufflerLoopTrace PRIVATE tests/LoopTrace.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerLoopTrace PRIVATE Source)
    target_compile_definitions(BeatShufflerLoopTrace PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerLoopTrace
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Calidad de los stems con la verdad exacta (StemGMD, IDMT-SMT-Drums).
    juce_add_console_app(BeatShufflerStemEval PRODUCT_NAME "BeatShufflerStemEval")
    target_sources(BeatShufflerStemEval PRIVATE tests/StemEval.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerStemEval PRIVATE Source)
    target_compile_definitions(BeatShufflerStemEval PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerStemEval
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Deteccion frente a bateria tocada de verdad (Groove MIDI Dataset con audio).
    juce_add_console_app(BeatShufflerGmdEval PRODUCT_NAME "BeatShufflerGmdEval")
    target_sources(BeatShufflerGmdEval PRIVATE tests/GmdEval.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerGmdEval PRIVATE Source)
    target_compile_definitions(BeatShufflerGmdEval PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerGmdEval
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # HTDemucs en C++ frente a PyTorch, capa a capa (referencias de train/referencias_cpp.py).
    juce_add_console_app(BeatShufflerDemucsCheck PRODUCT_NAME "BeatShufflerDemucsCheck")
    target_sources(BeatShufflerDemucsCheck PRIVATE tests/DemucsCheck.cpp Source/dsp/DemucsNet.cpp)
    target_include_directories(BeatShufflerDemucsCheck PRIVATE Source)
    target_compile_definitions(BeatShufflerDemucsCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(BeatShufflerDemucsCheck
        PRIVATE
            juce::juce_audio_basics
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags)

    # HQ con la red como lo usa un DAW: frecuencias de muestreo, casos limite, cancelacion y memoria.
    # Calidad de cada golpe segun lo que suena a la vez (kick, caja y hat juntos...).
    juce_add_console_app(BeatShufflerCoincideEval PRODUCT_NAME "BeatShufflerCoincideEval")
    target_sources(BeatShufflerCoincideEval PRIVATE tests/CoincideEval.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerCoincideEval PRIVATE Source)
    target_compile_definitions(BeatShufflerCoincideEval PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerCoincideEval
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Saca los fills del generador sobre un loop real para poder leerlos y medirlos.
    juce_add_console_app(BeatShufflerFillDump PRODUCT_NAME "BeatShufflerFillDump")
    target_sources(BeatShufflerFillDump PRIVATE tests/FillDump.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerFillDump PRIVATE Source)
    target_compile_definitions(BeatShufflerFillDump PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerFillDump
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Carga de archivos de audio: formatos, archivos malos y acierto de tempo y compases.
    juce_add_console_app(BeatShufflerDropCheck PRODUCT_NAME "BeatShufflerDropCheck")
    target_sources(BeatShufflerDropCheck PRIVATE tests/DropCheck.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerDropCheck PRIVATE Source)
    target_compile_definitions(BeatShufflerDropCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerDropCheck
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    juce_add_console_app(BeatShufflerHqCheck PRODUCT_NAME "BeatShufflerHqCheck")
    target_sources(BeatShufflerHqCheck PRIVATE tests/HqCheck.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerHqCheck PRIVATE Source)
    target_compile_definitions(BeatShufflerHqCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerHqCheck
        PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_formats
            juce::juce_dsp
            juce::juce_graphics
            juce::juce_data_structures
        PUBLIC
            juce::juce_recommended_config_flags)

    # Procesador + interfaz reales con una sesion simulada; guarda capturas PNG.
    juce_add_console_app(BeatShufflerUICheck PRODUCT_NAME "BeatShufflerUICheck")
    target_sources(BeatShufflerUICheck PRIVATE
        tests/UICheck.cpp
        ${BEATSHUFFLER_UI_SOURCES}
        ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerUICheck PRIVATE Source)
    target_compile_definitions(BeatShufflerUICheck PRIVATE
        JucePlugin_Name="BeatShuffler"
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerUICheck
        PRIVATE
            juce::juce_audio_utils
            juce::juce_audio_formats
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)

    # Huella exacta de los resultados del motor: una limpieza no puede cambiarla.
    juce_add_console_app(BeatShufflerGoldenCheck PRODUCT_NAME "BeatShufflerGoldenCheck")
    target_sources(BeatShufflerGoldenCheck PRIVATE tests/GoldenCheck.cpp ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerGoldenCheck PRIVATE Source)
    target_compile_definitions(BeatShufflerGoldenCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerGoldenCheck
        PRIVATE
            juce::juce_audio_utils
            juce::juce_audio_formats
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)

    # Latencia, fase y estereo del procesador real.
    juce_add_console_app(BeatShufflerAudioCheck PRODUCT_NAME "BeatShufflerAudioCheck")
    target_sources(BeatShufflerAudioCheck PRIVATE
        tests/AudioCheck.cpp
        ${BEATSHUFFLER_UI_SOURCES}
        ${BEATSHUFFLER_ENGINE_SOURCES})
    target_include_directories(BeatShufflerAudioCheck PRIVATE Source)
    target_compile_definitions(BeatShufflerAudioCheck PRIVATE
        JucePlugin_Name="BeatShuffler"
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_FLAC=1)
    target_link_libraries(BeatShufflerAudioCheck
        PRIVATE
            juce::juce_audio_utils
            juce::juce_audio_formats
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)

    # Host minimo: carga el .vst3 compilado como lo haria un DAW.
    juce_add_console_app(BeatShufflerLoadCheck PRODUCT_NAME "BeatShufflerLoadCheck")
    target_sources(BeatShufflerLoadCheck PRIVATE tests/PluginLoadCheck.cpp)
    target_compile_definitions(BeatShufflerLoadCheck PRIVATE
        JUCE_PLUGINHOST_VST3=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0)
    target_link_libraries(BeatShufflerLoadCheck
        PRIVATE
            juce::juce_audio_processors
            juce::juce_gui_basics
        PUBLIC
            juce::juce_recommended_config_flags)
endif()
