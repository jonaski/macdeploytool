// This file is part of macdeploytool, a fork of macdeployqt
//
// Copyright (C) 2016 The Qt Company Ltd.
// Copyright (C) 2026 Jonas Kvinge <jonas@jkvinge.net>
//
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR GPL-3.0-only WITH Qt-GPL-exception-1.0

#ifndef MACHOLOADCOMMANDS_H
#define MACHOLOADCOMMANDS_H

#include <QList>
#include <QString>

#include "dylibinfo.h"

// The load commands macdeploytool needs from a Mach-O binary, in load command order.
// For a fat binary these are collected from all architectures (unlike otool, which lists only the host architecture), with duplicates removed.
class MachOLoadCommands {
 public:
  QList<DylibInfo> dylibs;  // LC_ID_DYLIB, LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB
  QList<QString> rpaths;    // LC_RPATH

  // Reads the load commands of all architectures in the binary at path, keeping the first occurrence of each dylib and rpath.
  // Returns false and logs the error on failure.
  static bool Read(const QString &path, MachOLoadCommands &commands);
};

#endif  // MACHOLOADCOMMANDS_H
