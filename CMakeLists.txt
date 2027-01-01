cmake_minimum_required(VERSION 3.22)
project(Blessed VERSION 1.5.6 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(ASIO_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/ASIOSDK" CACHE PATH "ASIO SDK 2.3.4")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/JUCE/CMakeLists.txt")
    add_subdirectory(ThirdParty/JUCE juce EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.work/JUCE/CMakeLists.txt")
    add_subdirectory(.work/JUCE juce EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
                              GIT_TAG 8.0.8 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

function(fjord_effect target label code)
    set(formats VST3 Standalone)
    if(target STREQUAL "FjordAmp")
        set(maker "Borderline Personality")
        set(maker_code Bpln)
        set(bundle "audio.borderlinepersonality.blessed")
        if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
            list(APPEND formats AU)
            set(mac_options ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Blessed.svg"
                MICROPHONE_PERMISSION_ENABLED TRUE
                MICROPHONE_PERMISSION_TEXT "Blessed uses your audio interface or microphone to process live guitar input.")
        endif()
    else()
        set(maker "Fjord Audio")
        set(maker_code Fjrd)
        set(bundle "audio.fjord.${target}")
    endif()
    juce_add_plugin(${target}
        COMPANY_NAME "${maker}"
        PRODUCT_NAME "${label}"
        BUNDLE_ID "${bundle}"
        PLUGIN_MANUFACTURER_CODE ${maker_code}
        PLUGIN_CODE ${code}
        VST3_CATEGORIES Fx Distortion
        ${mac_options}
        FORMATS ${formats})
    if(TARGET ${target}_rc_lib)
        # JUCE 8.0.8 omits the version metadata dependency on incremental builds.
        get_target_property(generated_dir ${target} JUCE_GENERATED_SOURCES_DIRECTORY)
        get_target_property(info_file ${target} JUCE_INFO_FILE)
        add_custom_command(OUTPUT "${generated_dir}/${target}_resources.rc" APPEND DEPENDS "${info_file}")
    endif()
    target_compile_definitions(${target} PUBLIC
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(${target} PRIVATE juce::juce_audio_utils
                         PUBLIC juce::juce_recommended_config_flags)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /bigobj)
    endif()
    if(WIN32 AND EXISTS "${ASIO_SDK_DIR}/common/iasiodrv.h")
        target_include_directories(${target} PRIVATE "${ASIO_SDK_DIR}/common")
        target_compile_definitions(${target} PUBLIC JUCE_ASIO=1)
    endif()
endfunction()

option(FJORD_BUILD_LINK "Also build the local VST3 host" ON)
if(FJORD_BUILD_LINK)
    fjord_effect(FjordLink "Fjord Link" Fjlk)
    target_sources(FjordLink PRIVATE Source/Link.cpp)
    target_compile_definitions(FjordLink PUBLIC JUCE_PLUGINHOST_VST3=1)
endif()

juce_add_binary_data(FjordProfiles SOURCES Source/Profiles.bin)
fjord_effect(FjordAmp "Blessed" Blsd)
target_sources(FjordAmp PRIVATE Source/Amp.cpp Source/Editor.cpp Source/Engine.cpp Source/AmpConvolution.cpp Source/Pitch.cpp
                               Source/AmpTone.cpp Source/Doubler.cpp Source/Reference.cpp Source/Sheep.cpp)
target_link_libraries(FjordAmp PRIVATE juce::juce_dsp FjordProfiles)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    # JUCE 8 defines FFT::EngineImpl in the module's implementation unit.
    # Compile that unit once with the 256-4096 point real FFT backend.
    get_target_property(juce_modules juce::juce_dsp INTERFACE_JUCE_MODULE_PATH)
    set_source_files_properties("${juce_modules}/juce_dsp/juce_dsp.cpp" PROPERTIES HEADER_FILE_ONLY TRUE)
    target_sources(FjordAmp PRIVATE Source/WormDSP.cpp)
endif()
if(WIN32)
    configure_file(Source/WormArt.rc.in WormArt.rc @ONLY)
    target_sources(FjordAmp_VST3 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/WormArt.rc")
    target_sources(FjordAmp_Standalone PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/WormArt.rc")
else()
    juce_add_binary_data(WormArt HEADER_NAME WormData.h NAMESPACE WormData SOURCES Source/WormArt.zip)
    target_link_libraries(FjordAmp PRIVATE WormArt)
endif()

if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_sources(FjordAmp_Standalone PRIVATE Source/Standalone.cpp)
    target_compile_definitions(FjordAmp_Standalone PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_sources(FjordAmp PRIVATE Source/WindowVisibility_mac.mm)
    # JUCE writes moduleinfo.json after linking the VST3. Seal the final resources.
    foreach(target IN ITEMS FjordAmp_Standalone FjordAmp_AU FjordAmp_VST3)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:${target}>"
            COMMAND /usr/bin/codesign --verify --strict "$<TARGET_BUNDLE_DIR:${target}>"
            VERBATIM)
    endforeach()
endif()

option(FJORD_TESTS "Build offline processor tests" OFF)
if(FJORD_TESTS)
    enable_testing()
    add_executable(FjordTests Tests/ProcessorTest.cpp)
    if(WIN32)
        target_sources(FjordTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/WormArt.rc")
    endif()
    target_include_directories(FjordTests PRIVATE Source $<TARGET_PROPERTY:FjordAmp,INCLUDE_DIRECTORIES>)
    target_compile_definitions(FjordTests PRIVATE $<TARGET_PROPERTY:FjordAmp,COMPILE_DEFINITIONS>)
    target_link_libraries(FjordTests PRIVATE FjordAmp)
    add_test(NAME Processor COMMAND FjordTests)
    add_test(NAME FactoryPresets COMMAND FjordTests --presets "${CMAKE_CURRENT_SOURCE_DIR}/Presets")
endif()
