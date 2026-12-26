!use_client_core:HEADERS += \
    $$PWD/../include/uiapi/appstyle.h \
    $$PWD/../include/uiapi/customwidget.h \
    $$PWD/../include/uiapi/latencylabel.h

!use_client_core:SOURCES += \
    $$PWD/../src/uiapi/appstyle.cpp \
    $$PWD/../src/uiapi/customwidget.cpp \
    $$PWD/../src/uiapi/latencylabel.cpp

INCLUDEPATH += $$PWD/../include/uiapi
