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
TARGET = test_panelizer

QT += core testlib

INCLUDEPATH += $$absolute_path(../../../src)

HEADERS += \
	../../../src/autoroute/panelpresets.h \
	../../../src/autoroute/panelizerengine.h \
	../../../src/autoroute/panelizerseparators.h \
	../../../src/autoroute/binpacking/Rect.h \
	../../../src/autoroute/binpacking/GuillotineBinPack.h

# panelizerengine.cpp is the PURE half of the engine (geometry only). The
# emitting half, panelizerengine_emit.cpp, pulls FabExporter -> the whole app
# spine and is deliberately NOT linked here: that split is what keeps the
# layout maths golden-testable headless. Keep it that way.
SOURCES += \
	test_panelizer.cpp \
	../../../src/autoroute/panelpresets.cpp \
	../../../src/autoroute/panelizerengine.cpp \
	../../../src/autoroute/panelizerseparators.cpp \
	../../../src/autoroute/binpacking/Rect.cpp \
	../../../src/autoroute/binpacking/GuillotineBinPack.cpp
