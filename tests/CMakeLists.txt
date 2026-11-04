# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 REQUIRED COMPONENTS Test)

foreach(name IN ITEMS tst_geometry tst_protocol)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE qindaborders_core Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
endforeach()

# Two real PeerLinks over loopback TCP: handshake, wrong secret, frames.
add_executable(tst_peerlink tst_peerlink.cpp)
target_link_libraries(tst_peerlink PRIVATE qindaborders_service Qt6::Test)
add_test(NAME tst_peerlink COMMAND tst_peerlink)
