// This file is part of macdeploytool, a fork of macdeployqt
//
// Copyright (C) 2016 The Qt Company Ltd.
// Copyright (C) 2026 Jonas Kvinge <jonas@jkvinge.net>
//
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR GPL-3.0-only WITH Qt-GPL-exception-1.0

#include <QtGlobal>
#include <QtEndian>

#include <QByteArray>
#include <QFile>
#include <QList>
#include <QSet>
#include <QString>
#include <QVersionNumber>

#include "logging.h"
#include "macholoadcommands.h"

using namespace Qt::StringLiterals;

namespace {

// Constants and layouts from <mach-o/loader.h> and <mach-o/fat.h>.
// They are defined here, and all fields are read at fixed offsets, so that the parser does not depend on the macOS SDK or on the host byte order.

constexpr quint32 kMachOMagic = 0xfeedface;    // MH_MAGIC
constexpr quint32 kMachOCigam = 0xcefaedfe;    // MH_CIGAM
constexpr quint32 kMachOMagic64 = 0xfeedfacf;  // MH_MAGIC_64
constexpr quint32 kMachOCigam64 = 0xcffaedfe;  // MH_CIGAM_64
constexpr quint32 kFatMagic = 0xcafebabe;      // FAT_MAGIC
constexpr quint32 kFatMagic64 = 0xcafebabf;    // FAT_MAGIC_64

constexpr quint32 kLoadCommandReqDyld = 0x80000000;                        // LC_REQ_DYLD
constexpr quint32 kLoadCommandLoadDylib = 0xc;                             // LC_LOAD_DYLIB
constexpr quint32 kLoadCommandIdDylib = 0xd;                               // LC_ID_DYLIB
constexpr quint32 kLoadCommandLoadWeakDylib = 0x18 | kLoadCommandReqDyld;  // LC_LOAD_WEAK_DYLIB
constexpr quint32 kLoadCommandRPath = 0x1c | kLoadCommandReqDyld;          // LC_RPATH
constexpr quint32 kLoadCommandReexportDylib = 0x1f | kLoadCommandReqDyld;  // LC_REEXPORT_DYLIB

constexpr qint64 kMachHeaderSize = 28;     // sizeof(mach_header)
constexpr qint64 kMachHeader64Size = 32;   // sizeof(mach_header_64)
constexpr qint64 kMachHeaderNcmdsOffset = 16;
constexpr qint64 kMachHeaderSizeofcmdsOffset = 20;

constexpr quint32 kLoadCommandSize = 8;    // sizeof(load_command): cmd, cmdsize
constexpr quint32 kDylibCommandSize = 24;  // sizeof(dylib_command): cmd, cmdsize, name offset, timestamp, current version, compatibility version
constexpr quint32 kRPathCommandSize = 12;  // sizeof(rpath_command): cmd, cmdsize, path offset

constexpr qint64 kFatHeaderSize = 8;       // sizeof(fat_header): magic, nfat_arch
constexpr qint64 kFatArchSize = 20;        // sizeof(fat_arch): cputype, cpusubtype, offset, size, align
constexpr qint64 kFatArch64Size = 32;      // sizeof(fat_arch_64): cputype, cpusubtype, offset (64 bit), size (64 bit), align, reserved
constexpr qint64 kFatArchOffsetOffset = 8;

quint32 ReadUInt32(const char *data, const bool swap) {

  const quint32 value = qFromUnaligned<quint32>(data);
  return swap ? qbswap(value) : value;

}

QVersionNumber VersionFromUInt32(const quint32 version) {

  return QVersionNumber(static_cast<int>(version >> 16), static_cast<int>((version >> 8) & 0xff), static_cast<int>(version & 0xff));

}

// Reads the load commands of the single-architecture Mach-O image that starts at offset in file, and appends the dylibs and rpaths to commands.
// Returns false and sets error on failure.
bool ReadImage(QFile &file, const qint64 offset, MachOLoadCommands &commands, QString &error) {

  if (!file.seek(offset)) {
    error = u"truncated Mach-O header"_s;
    return false;
  }
  const QByteArray header = file.read(kMachHeaderSize);
  if (header.size() != kMachHeaderSize) {
    error = u"truncated Mach-O header"_s;
    return false;
  }

  // The magic is stored in the byte order of the image, so reading it in host byte order tells whether the rest of the image needs swapping.
  const quint32 magic = qFromUnaligned<quint32>(header.constData());
  qint64 header_size = 0;
  bool swap = false;
  switch (magic) {
    case kMachOMagic64:
      header_size = kMachHeader64Size;
      break;
    case kMachOCigam64:
      header_size = kMachHeader64Size;
      swap = true;
      break;
    case kMachOMagic:
      header_size = kMachHeaderSize;
      break;
    case kMachOCigam:
      header_size = kMachHeaderSize;
      swap = true;
      break;
    default:
      error = u"not a Mach-O file"_s;
      return false;
  }

  const quint32 ncmds = ReadUInt32(header.constData() + kMachHeaderNcmdsOffset, swap);
  const quint32 sizeofcmds = ReadUInt32(header.constData() + kMachHeaderSizeofcmdsOffset, swap);

  if (qint64(sizeofcmds) > file.size() - offset - header_size || !file.seek(offset + header_size)) {
    error = u"truncated load commands"_s;
    return false;
  }
  const QByteArray data = file.read(sizeofcmds);
  if (data.size() != qsizetype(sizeofcmds)) {
    error = u"truncated load commands"_s;
    return false;
  }

  // Returns the string at string_offset in the load command at position, or a null string if it is not within the command.
  const auto command_string = [&data](const qsizetype position, const quint32 command_size, const quint32 string_offset) {
    if (string_offset >= command_size) {
      return QString();
    }
    const char *string = data.constData() + position + string_offset;
    return QString::fromUtf8(string, static_cast<qsizetype>(qstrnlen(string, command_size - string_offset)));
  };

  qsizetype position = 0;
  for (quint32 i = 0; i < ncmds; ++i) {
    if (data.size() - position < qsizetype(kLoadCommandSize)) {
      error = u"truncated load commands"_s;
      return false;
    }
    const char *command = data.constData() + position;
    const quint32 cmd = ReadUInt32(command, swap);
    const quint32 cmdsize = ReadUInt32(command + 4, swap);
    if (cmdsize < kLoadCommandSize || qint64(cmdsize) > qint64(data.size() - position)) {
      error = u"invalid load command size"_s;
      return false;
    }

    switch (cmd) {
      case kLoadCommandIdDylib:
      case kLoadCommandLoadDylib:
      case kLoadCommandLoadWeakDylib:
      case kLoadCommandReexportDylib: {
        if (cmdsize < kDylibCommandSize) {
          break;
        }
        DylibInfo dylib;
        dylib.binary_path = command_string(position, cmdsize, ReadUInt32(command + 8, swap));
        dylib.current_version = VersionFromUInt32(ReadUInt32(command + 16, swap));
        dylib.compatibility_version = VersionFromUInt32(ReadUInt32(command + 20, swap));
        if (!dylib.binary_path.isNull()) {
          commands.dylibs.append(dylib);
        }
        break;
      }
      case kLoadCommandRPath: {
        if (cmdsize < kRPathCommandSize) {
          break;
        }
        const QString rpath = command_string(position, cmdsize, ReadUInt32(command + 8, swap));
        if (!rpath.isNull()) {
          commands.rpaths.append(rpath);
        }
        break;
      }
      default:
        break;
    }
    position += cmdsize;
  }

  return true;

}

}  // namespace

bool MachOLoadCommands::Read(const QString &path, MachOLoadCommands &commands) {

  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    LogError() << "Could not read Mach-O load commands from" << path << ":" << file.errorString();
    return false;
  }

  const QByteArray fat_header = file.read(kFatHeaderSize);
  if (fat_header.size() < qsizetype(sizeof(quint32))) {
    LogError() << "Could not read Mach-O load commands from" << path << ": not a Mach-O file";
    return false;
  }

  QString error;
  // The fat header and the fat architectures are always big endian.
  const quint32 magic = qFromBigEndian<quint32>(fat_header.constData());
  if (magic == kFatMagic || magic == kFatMagic64) {
    // Fat binary: read and process all slices
    const bool is64 = magic == kFatMagic64;
    const qint64 arch_size = is64 ? kFatArch64Size : kFatArchSize;
    quint32 arch_count = 0;
    if (fat_header.size() == kFatHeaderSize) {
      arch_count = qFromBigEndian<quint32>(fat_header.constData() + 4);
    }
    else {
      error = u"truncated fat header"_s;
    }
    for (quint32 i = 0; i < arch_count && error.isEmpty(); ++i) {
      QByteArray arch;
      if (file.seek(kFatHeaderSize + qint64(i) * arch_size)) {
        arch = file.read(arch_size);
      }
      if (arch.size() != arch_size) {
        error = u"truncated fat header"_s;
        break;
      }
      const char *arch_offset = arch.constData() + kFatArchOffsetOffset;
      const quint64 offset = is64 ? qFromBigEndian<quint64>(arch_offset) : qFromBigEndian<quint32>(arch_offset);
      if (offset >= quint64(file.size())) {
        error = u"truncated fat binary"_s;
        break;
      }
      ReadImage(file, qint64(offset), commands, error);
    }

    // The slices typically reference the same dylibs and rpaths
    QSet<QString> seen;
    commands.dylibs.removeIf([&seen](const DylibInfo &dylib) {
      if (seen.contains(dylib.binary_path)) {
        return true;
      }
      seen.insert(dylib.binary_path);
      return false;
    });
    commands.rpaths.removeDuplicates();
  }
  else {
    ReadImage(file, 0, commands, error);
  }

  if (!error.isEmpty()) {
    LogError() << "Could not read Mach-O load commands from" << path << ":" << error;
    return false;
  }

  return true;

}
