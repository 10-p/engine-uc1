#=============================================================================
# XInterface - UC1's HUD widgets and native menu system (AMenuBase)
#=============================================================================

project(XInterface CXX)

set(SRC_FILES
  "Src/AHudBase.cpp"
  "Src/AMenuBase.cpp"
  "Src/AMenuDefaults.cpp"
  "Src/AMenuDraw.cpp"
  "Src/AMenuInput.cpp"
  "Src/AMenuTick.cpp"
  "Src/AMenuTravel.cpp"
  "Src/AMenuVirtualKeyboard.cpp"
  "Src/APreCacheGame.cpp"
  "Src/XInterface.cpp"
)

add_library(${PROJECT_NAME} ${LIB_TYPE} ${SRC_FILES})

target_include_directories(${PROJECT_NAME}
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Inc
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Src
    ${CMAKE_SOURCE_DIR}/Source/Window/Inc
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  GPackage=GPackageXInterface
  ThisPackage=XInterface
)

# From XInterface/Src/makefile LIBS: Core, Engine, IpDrv, XGame
target_link_libraries(${PROJECT_NAME} PRIVATE Core Engine IpDrv XGame)
