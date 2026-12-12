# /*******************************************************************
#
# Part of the Fritzing project - http://fritzing.org
# Copyright (c) 2007-08 Fritzing
#
# Fritzing is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Fritzing is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Fritzing.  If not, see <http://www.gnu.org/licenses/>.
#
#********************************************************************/

HEADERS += \
#    src/partseditor/editabledatewidget.h \
#    src/partseditor/abstractconnectorinfowidget.h \
#    src/partseditor/mismatchingconnectorwidget.h \
#    src/partseditor/partseditorconnectoritem.h \
#    src/partseditor/singleconnectorinfowidget.h \
#    src/partseditor/partconnectorswidget.h \
#    src/partseditor/connectorsinfowidget.h \
#    src/partseditor/editablelinewidget.h \
#    src/partseditor/editabletextwidget.h \
#    src/partseditor/abstracteditablelabelwidget.h \
#    src/partseditor/partseditormainwindow.h \
#    src/partseditor/editablelabel.h \
#    src/partseditor/partspecificationswidget.h \
#    src/partseditor/addremovelistwidget.h \
#    src/partseditor/partseditorpaletteitem.h \
#    src/partseditor/addremoveconnectorbutton.h \
#    src/partseditor/connectorinforemovebutton.h \
#    src/partseditor/partseditorconnectorspaletteitem.h \
#    src/partseditor/partseditorconnectorsconnectoritem.h \
#    src/partseditor/partseditorlayerkinpaletteitem.h \
#    src/partseditor/partseditorconnectorslayerkinpaletteitem.h \
#    src/partseditor/partseditorview.h \
#    src/partseditor/partseditorviewswidget.h \
#    src/partseditor/fixfontsdialog.h \
    \
    src/partseditor/pemainwindow.h \
    src/partseditor/pemetadataview.h \
    src/partseditor/pepath.h \
    src/partseditor/peunits.h \
    src/partseditor/petransform.h \
    src/partseditor/peviewlayermap.h \
    src/partseditor/pealign.h \
    src/partseditor/pesvgeditor.h \
    src/partseditor/pesvgpartloader.h \
    src/partseditor/peprimitivegeom.h \
    src/partseditor/peitemplan.h \
    src/partseditor/peselfpaintitem.h \
    src/partseditor/pehistoryentrydialog.h \
    src/partseditor/pecommands.h \
    src/partseditor/peviewwriter.h \
    src/partseditor/pefzputil.h \
    src/partseditor/peterminal.h \
    src/partseditor/peconnectorsview.h \
    src/partseditor/peutils.h \
    src/partseditor/kicadmoduledialog.h \
    src/partseditor/hashpopulatewidget.h \
    src/partseditor/baseremovebutton.h \
    src/partseditor/tageditorwidget.h \
    src/partseditor/peengine/pepaint.h \
    src/partseditor/peengine/pelength.h \
    src/partseditor/peengine/petransform2d.h \
    src/partseditor/peengine/pelayoutstate.h \
    src/partseditor/peengine/penode.h \
    src/partseditor/peengine/pedocument.h \
    src/partseditor/peengine/perenderstate.h \
    src/partseditor/peengine/pegeom.h \
    src/partseditor/peengine/pescene.h \
    src/partseditor/peengine/peedit.h \
    src/partseditor/peengine/peundo.h \
    src/partseditor/peengine/pemodel.h \
    src/partseditor/peengine/peengine.h


SOURCES += \
 #   src/partseditor/editabledatewidget.cpp \
 #   src/partseditor/abstractconnectorinfowidget.cpp \
 #   src/partseditor/mismatchingconnectorwidget.cpp \
 #   src/partseditor/partseditorconnectoritem.cpp \
 #   src/partseditor/singleconnectorinfowidget.cpp \
 #   src/partseditor/partconnectorswidget.cpp \
 #   src/partseditor/connectorsinfowidget.cpp \
 #   src/partseditor/editablelinewidget.cpp \
 #   src/partseditor/editabletextwidget.cpp \
 #   src/partseditor/abstracteditablelabelwidget.cpp \
 #   src/partseditor/partseditormainwindow.cpp \
 #   src/partseditor/editablelabel.cpp \
 #   src/partseditor/partspecificationswidget.cpp \
 #   src/partseditor/addremovelistwidget.cpp \
 #   src/partseditor/partseditorpaletteitem.cpp \
 #   src/partseditor/partseditorconnectorspaletteitem.cpp \
 #   src/partseditor/partseditorconnectorsconnectoritem.cpp \
 #   src/partseditor/partseditorview.cpp \
 #   src/partseditor/partseditorviewswidget.cpp \
 #   src/partseditor/fixfontsdialog.cpp \
     \
    src/partseditor/pemainwindow.cpp \
    src/partseditor/pemetadataview.cpp \
    src/partseditor/pepath.cpp \
    src/partseditor/peunits.cpp \
    src/partseditor/peviewlayermap.cpp \
    src/partseditor/pealign.cpp \
    src/partseditor/pesvgeditor.cpp \
    src/partseditor/pesvgpartloader.cpp \
    src/partseditor/peprimitivegeom.cpp \
    src/partseditor/peitemplan.cpp \
    src/partseditor/petransform.cpp \
    src/partseditor/peselfpaintitem.cpp \
    src/partseditor/pehistoryentrydialog.cpp \
    src/partseditor/pecommands.cpp \
    src/partseditor/peviewwriter.cpp \
    src/partseditor/pefzputil.cpp \
    src/partseditor/peterminal.cpp \
    src/partseditor/peconnectorsview.cpp \
    src/partseditor/peutils.cpp \
    src/partseditor/kicadmoduledialog.cpp \
    src/partseditor/hashpopulatewidget.cpp \
    src/partseditor/tageditorwidget.cpp \
    src/partseditor/peengine/pepaint.cpp \
    src/partseditor/peengine/pelength.cpp \
    src/partseditor/peengine/petransform2d.cpp \
    src/partseditor/peengine/pelayoutstate.cpp \
    src/partseditor/peengine/penode.cpp \
    src/partseditor/peengine/pedocument.cpp \
    src/partseditor/peengine/perenderstate.cpp \
    src/partseditor/peengine/pegeom.cpp \
    src/partseditor/peengine/pescene.cpp \
    src/partseditor/peengine/peedit.cpp \
    src/partseditor/peengine/peundo.cpp \
    src/partseditor/peengine/pemodel.cpp
    
