# SPDX-License-Identifier: MIT

if(CONFIG_ZMK_KB_LINK_DISPLAY_NICE_VIEW)
  target_sources(app PRIVATE
    src/theme_store.c
    src/nice_view_screen.c
  )
  target_include_directories(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
endif()

if(CONFIG_ZMK_KB_LINK)
  target_sources(app PRIVATE
    src/phone.c
    src/usage.c
    src/behavior_link.c
  )
  target_include_directories(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  if(DEFINED KB_LINK_FW_REV)
    target_compile_definitions(app PRIVATE KB_LINK_FW_REV="${KB_LINK_FW_REV}")
  endif()
endif()
