# Reverbatim: a reverb fitted to the impulse response the user drops in.
# JUCE 8 (AGPLv3 option) for the plugin and its WebView editor: distributed under AGPLv3.
# JUCE lives in third_party/JUCE8 (8.0.15, with plugin/patches/juce8-linux-webview.patch applied).

set(THIRD_PARTY ${CMAKE_CURRENT_SOURCE_DIR}/../third_party)

# Every build of the VST3 goes into ~/.vst3, the folder Plectrify (and other Linux hosts) scan.
# -DREVERBATIM_COPY_PLUGIN=OFF to keep it in the build folder
option(REVERBATIM_COPY_PLUGIN "Copy the VST3 to REVERBATIM_VST3_DIR after every build" ON)
set(REVERBATIM_VST3_DIR "$ENV{HOME}/.vst3" CACHE PATH "Where the VST3 is copied after a build")
add_subdirectory(${THIRD_PARTY}/JUCE8 JUCE EXCLUDE_FROM_ALL)

juce_add_plugin(Reverbatim
	COMPANY_NAME "60 Cycle"
	# the codes are from when it was called Refit: hosts know the plugin by them, so they stay
	PLUGIN_MANUFACTURER_CODE Rfit
	PLUGIN_CODE Rfr1
	PRODUCT_NAME "Reverbatim"
	BUNDLE_ID io.github.60cycle.reverbatim
	# drawn in the .svg files beside them. The small one, up to 128 px, has a larger mark. Not used on Linux: there the window sets it (WebEditor.cpp)
	ICON_BIG ${CMAKE_CURRENT_SOURCE_DIR}/../logo/icon.png
	ICON_SMALL ${CMAKE_CURRENT_SOURCE_DIR}/../logo/icon-small.png
	FORMATS VST3 AU Standalone	# AU exists on macOS only; JUCE leaves it out elsewhere
	IS_SYNTH FALSE
	NEEDS_MIDI_INPUT FALSE
	NEEDS_MIDI_OUTPUT FALSE
	EDITOR_WANTS_KEYBOARD_FOCUS FALSE
	COPY_PLUGIN_AFTER_BUILD ${REVERBATIM_COPY_PLUGIN}
	VST3_COPY_DIR "${REVERBATIM_VST3_DIR}"
	NEEDS_WEB_BROWSER TRUE
	NEEDS_WEBVIEW2 TRUE
	NEEDS_CURL TRUE    # the update check on Linux; opened only when used, see below
	VST3_CATEGORIES Fx Reverb
	AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(Reverbatim PRIVATE
	Source/PluginProcessor.cpp Source/PluginProcessorFit.cpp Source/PluginProcessor.h Source/CpuMeter.h Source/SamplePlayer.h
	Source/Parameters.cpp Source/Parameters.h
	Source/PluginEditor.cpp Source/PluginEditor.h
	Source/WebEditor.cpp Source/WebEditor.h Source/UpdateCheck.h
	Source/FitLibrary.cpp Source/FitLibrary.h)

# the editor page is compiled in. It must be pure ASCII: WebKitGTK reads it as Latin-1 whatever it declares,
# and garbles every other character. Checked here, and again whenever the page changes
set(REVERBATIM_PAGE ${CMAKE_CURRENT_SOURCE_DIR}/../ui/index.html)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${REVERBATIM_PAGE})
file(READ ${REVERBATIM_PAGE} _pageHex HEX)
string(REGEX MATCHALL "[0-9a-f][0-9a-f]" _pageBytes "${_pageHex}")
list(FILTER _pageBytes INCLUDE REGEX "^[89a-f]")
if(_pageBytes)
	message(FATAL_ERROR "ui/index.html has non-ASCII characters: write them as &hellip; (HTML) or \\u2026 (script)")
endif()
juce_add_binary_data(ReverbatimUi SOURCES ${REVERBATIM_PAGE} ${CMAKE_CURRENT_SOURCE_DIR}/../logo/icon-small.png)

# the spaces Reverbatim comes with: the IR and its fit (factory/README.md). And the samples to hear them with (sample/README.md)
set(REVERBATIM_FACTORY)
foreach(_sample piano drums vocal)
	list(APPEND REVERBATIM_FACTORY ${CMAKE_CURRENT_SOURCE_DIR}/../sample/${_sample}.flac)
endforeach()
foreach(_space small_club theatre chamber_hall concert_hall church)
	list(APPEND REVERBATIM_FACTORY ${CMAKE_CURRENT_SOURCE_DIR}/../factory/${_space}.wav ${CMAKE_CURRENT_SOURCE_DIR}/../factory/${_space}.json)
endforeach()
juce_add_binary_data(ReverbatimFactory HEADER_NAME FactoryData.h NAMESPACE FactoryData SOURCES ${REVERBATIM_FACTORY})

# for working on Reverbatim: the window shows the CPU it takes. Off, that is not measured either
option(REVERBATIM_DEV "Developer build: a CPU readout in the window" OFF)

target_compile_definitions(Reverbatim PUBLIC
	REVERBATIM_DEV=$<BOOL:${REVERBATIM_DEV}>
	JUCE_WEB_BROWSER=1
	JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
	JUCE_LOAD_CURL_SYMBOLS_LAZILY=1
	JUCE_VST3_CAN_REPLACE_VST2=0
	JUCE_DISPLAY_SPLASH_SCREEN=0)

# libcurl is opened when the update check runs: with --as-needed the binaries don't need it to load, and a system
# without it only has no update check (build.yml checks this)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_link_options(Reverbatim PUBLIC LINKER:--as-needed)
endif()

target_link_libraries(Reverbatim PRIVATE
	reverbatimcore
	ReverbatimUi
	ReverbatimFactory
	juce::juce_gui_extra
	juce::juce_audio_utils
	juce::juce_audio_processors
	juce::juce_audio_formats
	juce::juce_dsp
	PUBLIC
	juce::juce_recommended_config_flags)

# LTO is nearly all of the build time, and only covers JUCE and the plugin code (reverbatimcore is built without it).
# On for the binaries that are released; -DREVERBATIM_LTO=OFF while developing
option(REVERBATIM_LTO "Link-time optimisation of the plugin" ON)
if(REVERBATIM_LTO)
	target_link_libraries(Reverbatim PUBLIC juce::juce_recommended_lto_flags)
	if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		# JUCE passes a plain -flto, which GCC links on one core
		target_link_libraries(Reverbatim PUBLIC $<$<CONFIG:Release>:-flto=auto>)
	endif()
endif()

# offline test of the processor (not part of the plugin)
add_executable(reverbatim-plugin-test EXCLUDE_FROM_ALL test/main.cpp)
target_link_libraries(reverbatim-plugin-test PRIVATE Reverbatim juce::juce_recommended_config_flags)
target_include_directories(reverbatim-plugin-test PRIVATE $<TARGET_PROPERTY:Reverbatim,INCLUDE_DIRECTORIES>)
target_compile_definitions(reverbatim-plugin-test PRIVATE $<TARGET_PROPERTY:Reverbatim,COMPILE_DEFINITIONS>)

# loads the built VST3 like a JUCE host does (not part of the plugin)
juce_add_console_app(reverbatim-host PRODUCT_NAME "reverbatim-host")
set_target_properties(reverbatim-host PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(reverbatim-host PRIVATE test/host.cpp)
target_compile_definitions(reverbatim-host PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(reverbatim-host PRIVATE juce::juce_audio_processors juce::juce_gui_basics juce::juce_recommended_config_flags)
