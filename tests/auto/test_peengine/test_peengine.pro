# /*******************************************************************
# Part of the Fritzing project - http://fritzing.org
# Copyright (c) 2026 Fritzing
# Fritzing is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
# Fritzing is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
# You should have received a copy of the GNU General Public License
# along with Fritzing. If not, see <http://www.gnu.org/licenses/>.
# ********************************************************************/

CONFIG += c++17
CONFIG += testcase
TARGET = test_peengine

QT += core xml testlib

INCLUDEPATH += $$absolute_path(../../../src)
INCLUDEPATH += $$absolute_path(../../../src/partseditor)

# S0 (docs/design/pe-engine-rewrite.md): the engine VALUE layer (color/paint/length/
# transform parsers). This suite links ONLY the pure peengine units -- it must NOT pull
# in the widget/DOM stack. The test class is declared inside test_peengine.cpp (see the
# in-source Q_OBJECT note in AGENTS.md 5) so qmake mocs the source and emits the .moc
# that CONFIG += testcase requires. All other sources are absolute per the path-keying
# hazard; do not add a $$files() self-glob.
SOURCES += test_peengine.cpp
SOURCES += $$absolute_path(../../../src/partseditor/peengine/pepaint.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/pelength.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/petransform2d.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/pelayoutstate.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/penode.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/pedocument.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/perenderstate.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/pegeom.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/pescene.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/peedit.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/peundo.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peengine/pemodel.cpp)
SOURCES += $$absolute_path(../../../src/svg/svgpathlexer.cpp)
SOURCES += $$absolute_path(../../../src/svg/svgpathparser.cpp)
SOURCES += $$absolute_path(../../../src/svg/svgpathgrammar.cpp)
SOURCES += $$absolute_path(../../../src/utils/textutils.cpp)
SOURCES += $$absolute_path(../../../src/utils/textmetrics.cpp)

HEADERS += $$absolute_path(../../../src/partseditor/peengine/pepaint.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/pelength.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/petransform2d.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/pelayoutstate.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/penode.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/pedocument.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/perenderstate.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/pegeom.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/pescene.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/peedit.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/peundo.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/pemodel.h)
HEADERS += $$absolute_path(../../../src/partseditor/peengine/peengine.h)
