#=============================================================================
# UC1ALAudio - Unreal Championship's audio device: the cooked XACT banks (tools/cook-audio.py of the shared cooker)
# played through OpenAL Soft the way the Xbox's XACT subsystem played them.
#
# Natively OpenAL is not linked: the device dlopens libopenal when it starts (the libopenal.so the build copies
# beside the binary), so only the headers are needed here. On the web it is linked. Vorbis is linked statically.
#=============================================================================

project(UC1ALAudio CXX)

file(GLOB SRC_FILES CONFIGURE_DEPENDS "Src/*.cpp")
add_library(${PROJECT_NAME} ${LIB_TYPE} ${SRC_FILES})

target_include_directories(${PROJECT_NAME}
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Inc
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Src
)
if(EMSCRIPTEN)
  # The web build links openal-soft (static, Web Audio backend; root CMakeLists.txt) and UC2ALBind fills its
  # table with the linked symbols.
  target_link_libraries(${PROJECT_NAME} PRIVATE OpenAL)
elseif(TARGET OpenAL)
  target_include_directories(${PROJECT_NAME} PRIVATE $<TARGET_PROPERTY:OpenAL,INTERFACE_INCLUDE_DIRECTORIES>)
  add_dependencies(${PROJECT_NAME} OpenAL)
elseif(DEFINED openalmingw_SOURCE_DIR)
  # Windows: the headers of OpenAL Soft's prebuilt release (cmake/OpenALMingw.cmake), whose DLL is loaded at run time.
  target_include_directories(${PROJECT_NAME} PRIVATE ${openalmingw_SOURCE_DIR}/include)
endif()

target_compile_definitions(${PROJECT_NAME} PRIVATE GPackage=GPackageUC1ALAudio ThisPackage=UC1ALAudio)

target_link_libraries(${PROJECT_NAME} PRIVATE Core Engine vorbis ogg)
if(ANDROID)
  # SDL's application events pause the output device while the app is in the background.
  target_link_libraries(${PROJECT_NAME} PRIVATE SDL2::SDL2-static)
endif()
