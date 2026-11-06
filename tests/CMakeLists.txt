# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 REQUIRED COMPONENTS Test)

foreach(name IN ITEMS tst_geometry tst_protocol tst_devicecaps)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE qindaborders_core Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
endforeach()

# Two real PeerLinks over loopback TCP: handshake, wrong secret, frames.
add_executable(tst_peerlink tst_peerlink.cpp)
target_link_libraries(tst_peerlink PRIVATE qindaborders_service Qt6::Test)
add_test(NAME tst_peerlink COMMAND tst_peerlink)

# The real Injector on the real /dev/uinput and the real kernel: no js* node
# for any of its devices, and each button comes out of the device that
# declares it. Opt-in (QINDABORDERS_LIVE_UINPUT=1) because it briefly adds
# input devices to the running desktop; it reports SKIP everywhere else,
# including inside a Portage sandbox. Run: ctest -L live --output-on-failure
add_executable(tst_injector_live tst_injector_live.cpp)
target_link_libraries(tst_injector_live PRIVATE qindaborders_service Qt6::Test)
add_test(NAME tst_injector_live COMMAND tst_injector_live)
set_tests_properties(tst_injector_live PROPERTIES LABELS live SKIP_REGULAR_EXPRESSION "SKIP +:")
