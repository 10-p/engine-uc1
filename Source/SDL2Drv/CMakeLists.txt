#=============================================================================
# SDL2Drv - SDL2 viewport/input driver
#
# SDL2 windowing, input and viewport management on every target.
#=============================================================================

project(SDL2Drv CXX)

set(SRC_FILES
  "Src/SDL2Client.cpp"
  "Src/SDL2Drv.cpp"
  "Src/SDL2InputTest.cpp"
  "Src/SDL2Pads.cpp"
  "Src/SDL2Split.cpp"
  "Src/SDL2Viewport.cpp"
  "Src/UC1Pad.cpp"
)

add_library(${PROJECT_NAME} ${LIB_TYPE} ${SRC_FILES})

target_include_directories(${PROJECT_NAME}
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Inc
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Src
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  GPackage=SDL2Drv
)

if(EMSCRIPTEN)
  target_link_libraries(${PROJECT_NAME} PRIVATE Core Engine)
else()
  target_link_libraries(${PROJECT_NAME} PRIVATE Core Engine SDL2::SDL2-static)
endif()

# uc1-padtest: the pad layer's headless test (UC1Pad.cpp on SDL virtual game controllers). Run it from the build
# tree: Source/SDL2Drv/uc1-padtest; exit status 0 when every check passes.
if(NOT EMSCRIPTEN AND NOT ANDROID)
  add_executable(uc1-padtest "Test/UC1PadTest.cpp" "Src/UC1Pad.cpp")
  target_include_directories(uc1-padtest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Src)
  if(MINGW)
    # As the game's exe: SDL.h renames `main` to `SDL_main`, and SDL2main's WinMain calls it.
    target_link_libraries(uc1-padtest PRIVATE -lmingw32 SDL2::SDL2main SDL2::SDL2-static)
  else()
    target_link_libraries(uc1-padtest PRIVATE SDL2::SDL2-static)
  endif()
endif()
