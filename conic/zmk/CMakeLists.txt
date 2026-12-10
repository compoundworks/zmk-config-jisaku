# Conic: the ZMK side (conic/zmk). See NOTES.md.
#
# The sources go into ZMK's own `app` library with target_sources(app ...), not into a
# zephyr_library() of their own. Reason (NOTES.md, check A): ZMK listeners are called in
# the order of the `.event_subscription` section, which is link order. `app` is created by
# Zephyr (cmake/modules/kernel.cmake) before module CMake files run, and ZMK's own
# app/CMakeLists.txt adds its sources after find_package(Zephyr) returns, so sources added
# here come before all of ZMK's in libapp.a. A separate zephyr_library() would be linked
# after `app` (ZEPHYR_LIBS order) and its listeners would come after ZMK's.

if(CONFIG_CONIC)
  if(NOT TARGET app)
    message(FATAL_ERROR "conic: the 'app' target does not exist yet; check A no longer holds")
  endif()

  set(CONIC_ZMK_DIR ${CMAKE_CURRENT_SOURCE_DIR})

  target_include_directories(app PRIVATE ${CONIC_ZMK_DIR}/include)

  # Keep conic_keys.c FIRST: its subscription must precede ZMK's hold-tap / combo / keymap.
  if(CONFIG_CONIC_KEY_LISTENER)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/conic_keys.c)
  endif()

  target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/conic_zmk.c)
  target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/reboot.c)

  if(CONFIG_CONIC_LINK_USB)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/link_uart.c)
  endif()

  if(CONFIG_CONIC_PERIPHERAL_CMD)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/peripheral_cmd.c)
  endif()

  if(CONFIG_CONIC_LISTENER_ORDER_CHECK)
    set_property(GLOBAL APPEND PROPERTY extra_post_build_commands
      COMMAND ${PYTHON_EXECUTABLE} ${CONIC_ZMK_DIR}/scripts/check_listener_order.py
              --nm ${CMAKE_NM}
              --elf ${ZEPHYR_BINARY_DIR}/${CONFIG_KERNEL_BIN_NAME}.elf
              --out ${ZEPHYR_BINARY_DIR}/conic_listener_order.txt
    )
  endif()
endif()
