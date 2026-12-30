# Unit tests for cfgchecker (no hardware, no GUI).
#   qmake && make && ./cfgchecker_test        (Windows: release\cfgchecker_test.exe)
QT       += core testlib
QT       -= gui
CONFIG   += console testcase
CONFIG   -= app_bundle
TEMPLATE  = app
TARGET    = cfgchecker_test
INCLUDEPATH += ../..
SOURCES  += tst_cfgchecker.cpp ../../cfgchecker.cpp ../../cfgexpander.cpp
HEADERS  += ../../cfgchecker.h ../../cfgexpander.h

# Same workaround MIPS.pro uses for the macOS SDK (Qt 6's yield intrinsic).
greaterThan(QT_MAJOR_VERSION, 5): macx: QMAKE_CXXFLAGS += -include arm_acle.h
CONFIG += sdk_no_version_check
