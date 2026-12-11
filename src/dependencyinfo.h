// This file is part of macdeploytool, a fork of macdeployqt
//
// Copyright (C) 2016 The Qt Company Ltd.
// Copyright (C) 2026 Jonas Kvinge <jonas@jkvinge.net>
//
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR GPL-3.0-only WITH Qt-GPL-exception-1.0

#ifndef DEPENDENCYINFO_H
#define DEPENDENCYINFO_H

#include <QList>
#include <QString>
#include <QVersionNumber>

#include "dylibinfo.h"

class DependencyInfo {
 public:
  QString install_name;
  QString binary_path;
  QVersionNumber current_version;
  QVersionNumber compatibility_version;
  QList<DylibInfo> dependencies;
};

#endif  // DEPENDENCYINFO_H
