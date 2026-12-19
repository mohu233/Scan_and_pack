include(warehouse_flow_smoke.pro)
QT += testlib
TARGET = loose_sealing_smoke
SOURCES -= warehouse_flow_smoke.cpp
SOURCES += loose_sealing_smoke.cpp
