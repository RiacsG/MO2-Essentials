#include <QSaveFile>
#include <QFile>
#include <QTemporaryFile>
#include <QDebug>
#include <report.h>
#include <mutex>
#include <set>
#include <map>
#include "restoreguard.h"
#include "settings.h"
#include <QElapsedTimer>
#include <vector>
#include "debugtrace.h"
#include "hierarchy.h"
#include "suspensionplan.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <QObject>
#include <QCoreApplication>
#include <QVariantMap>
#include <QDir>
#include <QCryptographicHash>
#include <QSettings>
#include <QFileInfo>
#include <QUuid>
#include <algorithm>

#include <imoinfo.h>
#include <log.h>
#include <pluginsetting.h>

#include <mo.h>

#include "plugin.h"

namespace SubSeparator {

namespace {
const auto suspensionKey = QStringLiteral("suspension044/checkpoint");
const auto recoveryKey = QStringLiteral("suspension044/recovery");
QString legacyKey(const QString& path, const QString& field) {
    const auto normalized = QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();
    const auto hash = QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("profile042_") + QString::fromLatin1(hash) + QStringLiteral("_") + field;
}
QString metadataPath(const QString& path) {
    return QDir(path).filePath(QStringLiteral("SubSeparator.ini"));
}
QString separatorId(const QSharedPointer<ModInfo>& mod) {
    const auto key = QStringLiteral("separatorId043");
    auto id = mod->pluginSetting(Plugin::METADATA_NAMESPACE, key, QString()).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        mod->setPluginSetting(Plugin::METADATA_NAMESPACE, key, id);
    }
    return id;
}
QString valueKey(const QSharedPointer<ModInfo>& mod, const QString& field) {
    return QStringLiteral("separators/") + separatorId(mod) + QStringLiteral("/") + field;
}
// QSettings instances for the same path share pending writes. A second handle
// alone cannot prove that either MO2's ID or our conversion reached disk.
template<class Check>
bool verifyMigrationFile(const QString& filename, Check check) {
    QFile source(filename);
    QTemporaryFile snapshot;
    if (!source.open(QIODevice::ReadOnly) || !snapshot.open()) return false;
    const auto data = source.readAll();
    if (source.error() != QFileDevice::NoError || data.isEmpty() || data.size() != source.size() ||
        snapshot.write(data) != data.size() || !snapshot.flush()) return false;
    snapshot.close();
    QSettings disk(snapshot.fileName(), QSettings::IniFormat);
    return check(disk) && disk.status() == QSettings::NoError;
}

// After a failed sync, even a schema value can still exist in the process
// cache. Quarantine only that profile until a clean launch can read the file.
std::mutex migrationMutex;
std::set<QString> failedProfiles;
bool migrationBlocked(const QString& path) {
    const std::lock_guard migrationLock(migrationMutex);
    return !failedProfiles.empty() && failedProfiles.contains(QDir::cleanPath(path).toCaseFolded());
}
bool deferMigration(const QString& path) {
    {
        const std::lock_guard migrationLock(migrationMutex);
        if (!failedProfiles.insert(QDir::cleanPath(path).toCaseFolded()).second) return false;
    }
    qWarning() << "MO2 Essentials could not verify profile migration" << path;
    MO2_TRACE(QStringLiteral("MIGRATION deferred profile=%1").arg(path));
    return false;
}

struct MigrationBatch {
    // Share verified IDs across the one-time scan, never across launches.
    std::map<QString, QString> verifiedIds;
};

bool migrateProfile(const QString& path, bool allowLegacy, MigrationBatch& batch) try {
    if (path.isEmpty() || ModInfo::getNumMods() == 0 || migrationBlocked(path)) return false;
    if (!QDir(path).exists()) return deferMigration(path);
    const auto filename = metadataPath(path);
    QSettings file(filename, QSettings::IniFormat);
    const auto schemaKey = QStringLiteral("schema");
    const auto schema = file.value(schemaKey);
    if (file.status() != QSettings::NoError) return deferMigration(path);
    if (schema.isValid()) return schema.toInt() == 1 ? true : deferMigration(path);
    // An unversioned partial hierarchy is not a blank destination.
    if (!file.childKeys().isEmpty() || !file.childGroups().isEmpty() ||
        file.status() != QSettings::NoError) return deferMigration(path);

    std::map<QString, int> fields;
    const auto idKey = QStringLiteral("separatorId043");
    const auto idPath = QStringLiteral("Plugins/") + QString::fromLatin1(Plugin::METADATA_NAMESPACE)
                      + QStringLiteral("/") + idKey;
    const auto migrationModCount = ModInfo::getNumMods();
    for (unsigned int i = 0; i < migrationModCount; ++i) {
        const auto mod = ModInfo::getByIndex(i);
        if (!mod) return deferMigration(path);
        if (!mod->isSeparator()) continue;
        const auto id = separatorId(mod);
        const auto meta = QDir(mod->absolutePath()).filePath(QStringLiteral("meta.ini"));
        if (id.isEmpty() || mod->pluginSetting(Plugin::METADATA_NAMESPACE, idKey, QString()).toString() != id)
            return deferMigration(path);
        const auto [it, inserted] = batch.verifiedIds.emplace(meta, id);
        if (it->second != id) return deferMigration(path);
        if (inserted && !verifyMigrationFile(meta, [&](QSettings& disk) {
                return disk.value(idPath).toString() == id;
            })) {
            batch.verifiedIds.erase(it);
            return deferMigration(path);
        }
        const auto prefix = QStringLiteral("separators/") + id + QStringLiteral("/");
        for (const auto& field : {QStringLiteral("nest"), QStringLiteral("ownershipSize041")}) {
            const int fallback = field == QStringLiteral("nest") ? 0 : -1;
            const auto old = allowLegacy ? mod->pluginSetting(Plugin::METADATA_NAMESPACE, legacyKey(path, field), QVariant()) : QVariant();
            const auto value = old.isValid() ? old : (allowLegacy ?
                mod->pluginSetting(Plugin::METADATA_NAMESPACE, field, fallback) : QVariant(fallback));
            bool converted = false;
            const int number = value.toInt(&converted);
            if (!converted || number < fallback || !fields.emplace(prefix + field, number).second)
                return deferMigration(path);
        }
    }
    if (ModInfo::getNumMods() != migrationModCount) return deferMigration(path);
    file.setAtomicSyncRequired(true);
    for (const auto& [key, number] : fields) file.setValue(key, number);
    file.setValue(schemaKey, 1);
    file.sync();
    if (file.status() != QSettings::NoError || !verifyMigrationFile(filename, [&](QSettings& disk) {
            if (disk.value(schemaKey).toInt() != 1) return false;
            for (const auto& [key, number] : fields) {
                bool converted = false;
                const int readNumber = disk.value(key).toInt(&converted);
                if (!converted || readNumber != number) return false;
            }
            return true;
        })) return deferMigration(path);
    return true;
} catch (...) {
    // ModInfo::getByIndex may throw if a refresh shortened the collection.
    return deferMigration(path);
}
QString activePath() { return Settings::instance().m_organizer.profilePath(); }
QString migrationMarker(const QString& path) {
    QDir parent(path); parent.cdUp();
    return parent.filePath(QStringLiteral(".SubSeparator043-migrated.ini"));
}
bool ensureProfile(const QString& path) {
    if (path.isEmpty() || migrationBlocked(path)) return false;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    const auto schema = file.value(QStringLiteral("schema"));
    if (file.status() != QSettings::NoError) return deferMigration(path);
    if (schema.isValid()) return schema.toInt() == 1 ? true : deferMigration(path);
    QSettings marker(migrationMarker(path), QSettings::IniFormat);
    const bool completed = marker.value(QStringLiteral("complete"), false).toBool();
    if (marker.status() != QSettings::NoError) return deferMigration(path);
    MigrationBatch batch;
    return migrateProfile(path, !completed, batch);
}
int readProfileValue(const QSharedPointer<ModInfo>& mod, const QString& field, int fallback, const QString& path) {
    if (!mod || !mod->isSeparator() || path.isEmpty()) return fallback;
    if (!ensureProfile(path)) return fallback;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    if (file.contains(suspensionKey)) return fallback;
    return file.value(valueKey(mod, field), fallback).toInt();
}
void writeProfileValue(const QSharedPointer<ModInfo>& mod, const QString& field, int value) {
    const auto path = activePath();
    if (!mod || !mod->isSeparator() || path.isEmpty() || !QDir(path).exists()) return;
    if (!ensureProfile(path)) return;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    if (file.contains(suspensionKey)) return; // Disabled edits cannot alter the saved hierarchy.
    MO2_TRACE_SCOPE("writeProfileValue");
    MO2_TRACE(QStringLiteral("separator=%1 field=%2 value=%3").arg(mod->name()).arg(field).arg(value));
    file.setValue(valueKey(mod, field), value);
    file.sync();
}
}

#ifdef MO2_ESSENTIALS_DIAGNOSTIC
namespace {
struct VerifiedChild {
    QString path, name, parent;
    int priority;
    QElapsedTimer clock;
};
std::vector<VerifiedChild> watched;
}

void traceWatchFiles(const QString& event) noexcept {
    try {
        QStringList sampled;
        for (const auto& w : watched) {
            if (sampled.contains(w.path)) continue;
            sampled.append(w.path);
            traceIntegrityDisk(w.path, event, true);
        }
    } catch (...) {}
}

void traceObservedParent(const QString& path, const QString& name, const QString& owner, int priority) noexcept {
    try {
        for (auto& w : watched) {
            if (QDir::cleanPath(path) != QDir::cleanPath(w.path) || name != w.name || (owner == w.parent && priority == w.priority)) continue;
            Diagnostic::write(QStringLiteral("INTEGRITY transition profile=%1 name=%2 elapsedMs=%3 oldParent=%4 parent=%5 oldPriority=%6 priority=%7")
                .arg(QDir(path).dirName(), name).arg(w.clock.elapsed()).arg(w.parent, owner).arg(w.priority).arg(priority));
            w.parent = owner;
            w.priority = priority;
        }
    } catch (...) {}
}

void traceCommit(const QString& path, const QString& name, const QString& owner, int priority) noexcept {
    try {
        VerifiedChild w{path, name, owner, priority, {}};
        w.clock.start();
        for (auto it = watched.begin(); it != watched.end(); ) {
            if (it->path == path && it->name == name) it = watched.erase(it);
            else ++it;
        }
        watched.push_back(w);
        Diagnostic::write(QStringLiteral("INTEGRITY commit profile=%1 priority=%2 parent=%3 name=%4")
            .arg(QDir(path).dirName()).arg(priority).arg(owner, name));
        traceIntegrityDisk(path, QStringLiteral("verified"));
    } catch (...) {}
}

// Independent file observations. Never call separatorId(), ensureProfile()
// or the migration/writer paths while collecting evidence.
void traceIntegrityDisk(const QString& path, const QString& event, bool force) noexcept {
    try {
        if (path.isEmpty()) return;
        static std::map<QString, QByteArray> fingerprints;
        for (const auto& leaf : {QStringLiteral("modlist.txt"), QStringLiteral("SubSeparator.ini")}) {
            const auto filename = QDir(path).filePath(leaf);
            QFile input(filename);
            const bool opened = input.open(QIODevice::ReadOnly);
            const auto data = opened ? input.readAll() : QByteArray();
            input.close();
            const auto digest = opened ? QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() : QByteArray("unavailable");
            if (!force && fingerprints[filename] == digest) continue;
            fingerprints[filename] = digest;
            QStringList rows;
            if (opened && leaf == QStringLiteral("modlist.txt")) {
                const auto lines = QString::fromUtf8(data).split(QLatin1Char('\n'));
                QStringList ordered;
                int ordinal = 0;
                for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
                    const auto line = it->trimmed();
                    if (line.size() < 2 || !QStringLiteral("+-*").contains(line.front())) continue;
                    if (line.endsWith(QStringLiteral("_separator"), Qt::CaseInsensitive))
                        rows << QString::number(ordinal) + QStringLiteral("=") + line.mid(1);
                    ordered.append(line.mid(1));
                    ++ordinal;
                }
                for (const auto& w : watched) {
                    if (w.path != path) continue;
                    const auto pos = ordered.indexOf(w.name);
                    Diagnostic::write(QStringLiteral("INTEGRITY saved event=%1 profile=%2 elapsedMs=%3 ordinal=%4 before=%5 after=%6 name=%7")
                        .arg(event, QDir(path).dirName()).arg(w.clock.elapsed()).arg(pos)
                        .arg(pos > 0 ? ordered.value(pos - 1) : QString(),
                             pos >= 0 ? ordered.value(pos + 1) : QString(), w.name));
                }
            } else if (opened) {
                for (const auto& raw : data.split('\n')) {
                    const auto line = raw.trimmed();
                    if (line.startsWith('[') || line.contains("nest=") || line.contains("ownershipSize041="))
                        rows << QString::fromUtf8(line);
                }
            }
            Diagnostic::write(QStringLiteral("INTEGRITY disk event=%1 profile=%2 file=%3 hash=%4 rows=%5")
                .arg(event, QDir(path).dirName(), leaf, QString::fromLatin1(digest), rows.join(QStringLiteral("|"))));
        }
    } catch (...) {}
}
#endif

void migrateExistingProfiles() {
    const auto path = activePath();
    if (path.isEmpty() || ModInfo::getNumMods() == 0) return;
    const auto completeKey = QStringLiteral("complete");
    QSettings marker(migrationMarker(path), QSettings::IniFormat);
    const bool complete = marker.value(completeKey, false).toBool();
    if (marker.status() != QSettings::NoError) {
        MOBase::reportError(QObject::tr("MO2 Essentials cannot read the profile migration record. Check the profiles folder and restart MO2."));
        return;
    }
    if (complete) return;
    QDir parent(path);
    if (!parent.cdUp() || !parent.isReadable()) {
        MOBase::reportError(QObject::tr("MO2 Essentials cannot enumerate the profiles folder. Check access and restart MO2."));
        return;
    }

    MigrationBatch batch;
    QStringList failed;
    const auto activeKey = QDir::cleanPath(path).toCaseFolded();
    if (!migrateProfile(path, true, batch)) failed.append(QDir(path).dirName());
    for (const auto& name : parent.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden)) {
        const auto candidate = parent.filePath(name);
        if (QDir::cleanPath(candidate).toCaseFolded() == activeKey) continue;
        if (!QDir(candidate).isReadable()) {
            deferMigration(candidate);
            failed.append(name);
            continue;
        }
        if (QFileInfo::exists(QDir(candidate).filePath(QStringLiteral("modlist.txt"))) &&
            !migrateProfile(candidate, true, batch)) failed.append(name);
    }
    if (!failed.isEmpty()) {
        MOBase::reportError(QObject::tr("MO2 Essentials could not verify separator data for these profiles. "
            "Avoid editing them. Check profile and separator file permissions, then restart MO2 to retry.\n\n%1")
            .arg(failed.join(QLatin1Char('\n'))));
        return;
    }
    marker.setAtomicSyncRequired(true);
    marker.setValue(completeKey, true);
    marker.sync();
    if (marker.status() != QSettings::NoError || !verifyMigrationFile(migrationMarker(path), [&](QSettings& disk) {
            return disk.value(completeKey, false).toBool();
        })) {
        MOBase::reportError(QObject::tr("MO2 Essentials verified the profiles but could not verify the completion record. "
            "Check write access to the profiles folder and restart MO2. Converted profiles will be kept."));
    }
}

QString pathForProfile(const QString& name) {
    const auto path = activePath();
    if (path.isEmpty() || name.isEmpty()) return {};
    QDir parent(path);
    if (!parent.cdUp()) return {};
    return parent.filePath(name);
}
int getNestForProfile(const QSharedPointer<ModInfo>& mod, const QString& path) {
    return std::max(0, readProfileValue(mod, QStringLiteral("nest"), 0, path));
}
int getMaxSizeForProfile(const QSharedPointer<ModInfo>& mod, const QString& path) {
    return readProfileValue(mod, QStringLiteral("ownershipSize041"), -1, path);
}
int getNest(const QSharedPointer<ModInfo>& mod) { return getNestForProfile(mod, activePath()); }
void setNest(const QSharedPointer<ModInfo>& mod, int nest) { writeProfileValue(mod, QStringLiteral("nest"), nest); }
int getMaxSize(const QSharedPointer<ModInfo>& mod) { return getMaxSizeForProfile(mod, activePath()); }
void setMaxSize(const QSharedPointer<ModInfo>& mod, int maxSize) { writeProfileValue(mod, QStringLiteral("ownershipSize041"), maxSize); }

bool subSeparatorsEnabledForProfile(const QString& path) {
    if (path.isEmpty()) return true; // No active profile yet.
    if (migrationBlocked(path)) return false;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    return !file.contains(suspensionKey);
}

namespace {
using MovementPlan::Kind;
using MovementPlan::Layout;
// Numeric native indexes are ephemeral; use names, plus an existing stable
// separator GUID. A rename/recreation never inherits a saved header by index.
QString suspensionIdentity(const MovementPlan::Entry& row) {
    const auto mod = ModInfo::getByIndex(row.id);
    if (!mod || mod->name().isEmpty()) return {};
    if (row.kind == Kind::Separator && mod->isSeparator())
        return QStringLiteral("S:") + separatorId(mod) + QStringLiteral(":") + mod->name();
    if (row.kind == Kind::Mod && !mod->isSeparator())
        return QStringLiteral("M:") + mod->name();
    if (row.kind == Kind::Special)
        return QStringLiteral("X:") + mod->name();
    return {};
}

QByteArray makeCheckpoint(const Layout& rows) {
    if (!MovementPlan::owners(rows)) return {};
    QJsonArray records;
    std::set<QString> identities;
    for (const auto& row : rows) {
        const auto identity = suspensionIdentity(row);
        if (identity.isEmpty() || !identities.insert(identity).second) return {};
        QJsonObject record;
        record.insert(QStringLiteral("identity"), identity);
        record.insert(QStringLiteral("kind"), static_cast<int>(row.kind));
        record.insert(QStringLiteral("depth"), row.depth);
        record.insert(QStringLiteral("limit"), row.limit);
        records.append(record);
    }
    QJsonObject root;
    root.insert(QStringLiteral("schema"), 1);
    root.insert(QStringLiteral("rows"), records);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

struct MappedSuspension {
    Layout saved, current;
    std::map<int, int> nativeIds;
};
std::optional<MappedSuspension> mapCheckpoint(const QByteArray& bytes, const Layout& rows) {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
    const auto root = doc.object();
    if (root.value(QStringLiteral("schema")).toInt(-1) != 1 ||
        !root.value(QStringLiteral("rows")).isArray()) return std::nullopt;
    MappedSuspension mapped;
    std::map<QString, int> identities;
    const auto records = root.value(QStringLiteral("rows")).toArray();
    if (records.isEmpty()) return std::nullopt;
    for (const auto& record : records) {
        if (!record.isObject()) return std::nullopt;
        const auto obj = record.toObject();
        const auto key = obj.value(QStringLiteral("identity")).toString();
        const int kind = obj.value(QStringLiteral("kind")).toInt(-1);
        const int depth = obj.value(QStringLiteral("depth")).toInt(-1);
        const int limit = obj.value(QStringLiteral("limit")).toInt(-2);
        const int id = static_cast<int>(mapped.saved.size());
        if (key.isEmpty() || !identities.emplace(key, id).second ||
            kind < static_cast<int>(Kind::Mod) || kind > static_cast<int>(Kind::Special) ||
            depth < 0 || depth > static_cast<int>(Hierarchy::liveDepth) || limit < -1 ||
            (kind != static_cast<int>(Kind::Separator) && (depth != 0 || limit != -1)))
            return std::nullopt;
        mapped.saved.push_back({id, static_cast<Kind>(kind), depth, limit});
    }
    if (!MovementPlan::owners(mapped.saved)) return std::nullopt;
    int next = static_cast<int>(mapped.saved.size());
    std::set<QString> liveIdentities;
    for (auto row : rows) {
        const auto key = suspensionIdentity(row);
        if (key.isEmpty() || !liveIdentities.insert(key).second) return std::nullopt;
        auto found = identities.find(key);
        if (found == identities.end()) found = identities.emplace(key, next++).first;
        if (!mapped.nativeIds.emplace(found->second, row.id).second) return std::nullopt;
        row.id = found->second;
        mapped.current.push_back(row);
    }
    return mapped;
}
} // namespace

namespace {
QString guardFile(const QString& p) { return QDir(p).filePath(QStringLiteral("EssentialsRestore044.dat")); }
bool saveAtomic(const QString& p,const QByteArray& bytes) {
    QSaveFile out(p);
    return !bytes.isEmpty() && out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size() && out.commit();
}
QByteArray guardDigest(const QString& p,const QByteArray& pair) {
    return QCryptographicHash::hash(QDir::cleanPath(p).toUtf8()+'\n'+pair,QCryptographicHash::Sha256).toHex();
}
}
// The passive scan never migrates a profile or assigns a new GUID. It only
// accepts complete ascending priority lists with existing stable identities.
std::optional<Layout> inspectRestoreOrder(const QString& p,const std::vector<int>& order) {
    if (p.isEmpty() || p!=activePath() || migrationBlocked(p) || order.empty() ||
        order.size()!=static_cast<size_t>(ModInfo::getNumMods())) return {};
    QSettings ini(metadataPath(p),QSettings::IniFormat);
    if (ini.value(QStringLiteral("schema"),0).toInt()!=1 || ini.contains(suspensionKey)) return {};
    Layout result;
    result.reserve(order.size());
    std::set<QString> seen;
    std::set<int> indexes;
    bool restoreScanReachedSpecialRows=false;
    for (const auto id:order) {
        if (id<0 || static_cast<size_t>(id)>=order.size() || !indexes.insert(id).second) return {};
        const auto mod=ModInfo::getByIndex(id);
        if (!mod) return {};
        if (mod->hasAutomaticPriority() || mod->isBackup() || mod->isOverwrite()) {
            restoreScanReachedSpecialRows=true;
            result.push_back({id,Kind::Special});
        } else if (restoreScanReachedSpecialRows) return {};
        else if (!mod->isSeparator()) result.push_back({id,Kind::Mod});
        else {
            const auto guid=mod->pluginSetting(Plugin::METADATA_NAMESPACE,QStringLiteral("separatorId043"),QString()).toString();
            if (guid.isEmpty() || !seen.insert(guid).second) return {};
            const auto prefix=QStringLiteral("separators/")+guid+QStringLiteral("/");
            bool d=false,l=false;
            int depth=ini.value(prefix+QStringLiteral("nest"),0).toInt(&d);
            int limit=ini.value(prefix+QStringLiteral("ownershipSize041"),-1).toInt(&l);
            if (!d || !l || depth<0 || limit < -1) return {};
            result.push_back({id,Kind::Separator,depth,limit});
        }
    }
    if (ini.status()!=QSettings::NoError || activePath()!=p) return {};
    return result;
}

void recordRestorePair(const QString& p,const Layout& before,const Layout& after) noexcept {
    try {
        if (p.isEmpty() || p!=activePath() || !subSeparatorsEnabledForProfile(p) ||
            MovementPlan::ids(before)==MovementPlan::ids(after)) return;
        std::map<int,MovementPlan::Entry> indexed;
        for (const auto& row: after) indexed.emplace(row.id,row);
        Layout candidate;
        for (const auto& row: before) candidate.push_back(indexed.at(row.id));
        if (!RestoreGuard::matches(before,after,candidate)) return;
        const auto a=makeCheckpoint(before), b=makeCheckpoint(after);
        if (a.isEmpty() || b.isEmpty()) return;
        const QByteArray pair=a+'\n'+b;
        if (saveAtomic(guardFile(p),guardDigest(p,pair)+'\n'+pair)) {
            MO2_TRACE(QStringLiteral("RESTORE checkpoint saved profile=%1").arg(QDir(p).dirName()));
        } else { MO2_TRACE(QStringLiteral("RESTORE checkpoint unavailable")); }
    } catch (...) {}
}
std::optional<Layout> matchingRestore(const QString& p,const Layout& live) {
    if (p.isEmpty() || p!=activePath() || !subSeparatorsEnabledForProfile(p)) return {};
    QFile file(guardFile(p));
    if (!file.open(QIODevice::ReadOnly) || file.size()>32*1024*1024) return {};
    const auto lines=file.readAll().split('\n');
    if (lines.size()!=3 || guardDigest(p,lines[1]+'\n'+lines[2])!=lines[0]) return {};
    auto decode=[&](const QByteArray& data)->Layout {
        auto mapped=mapCheckpoint(data,live);
        if (!mapped || mapped->saved.size()!=live.size()) return {};
        for (auto& row: mapped->saved) {
            const auto it=mapped->nativeIds.find(row.id);
            if (it==mapped->nativeIds.end()) return {};
            row.id=it->second;
        }
        return mapped->saved;
    };
    auto old=decode(lines[1]);
    if (!RestoreGuard::matches(old,decode(lines[2]),live)) return {};
    return old;
}
bool writeRestoreFields(const QString& p,const Layout& from,const Layout& to,bool backup) {
    if (p.isEmpty() || activePath()!=p || migrationBlocked(p) || from.size()!=to.size()) return false;
    QSettings ini(metadataPath(p),QSettings::IniFormat);
    ini.setAtomicSyncRequired(true);
    ini.sync();
    if (ini.status()!=QSettings::NoError || ini.contains(suspensionKey)) return false;
    std::map<QString,int> fields;
    std::set<QString> guids;
    for (size_t i=0;i<from.size();++i) {
        const auto& a=from[i]; const auto& b=to[i];
        if (a.id!=b.id || a.kind!=b.kind) return false;
        if (a.kind!=Kind::Separator) continue;
        const auto mod=ModInfo::getByIndex(a.id);
        if (!mod || !mod->isSeparator() || !guids.insert(separatorId(mod)).second) return false;
        if (a.depth!=b.depth) fields.emplace(valueKey(mod,QStringLiteral("nest")),b.depth);
        if (a.limit!=b.limit) fields.emplace(valueKey(mod,QStringLiteral("ownershipSize041")),b.limit);
    }
    if (fields.empty()) return false;
    if (backup) {
        QFile input(metadataPath(p));
        if (!input.open(QIODevice::ReadOnly)) return false;
        const auto bytes=input.readAll();
        if (input.error()!=QFileDevice::NoError || bytes.size()!=input.size() ||
            !saveAtomic(metadataPath(p)+QStringLiteral(".pre-restore.bak"),bytes)) return false;
    }
    if (activePath()!=p) return false;
    for (const auto& [key,val]:fields) ini.setValue(key,val);
    ini.sync();
    if (ini.status()!=QSettings::NoError) return false;
    for (const auto& [key,val]:fields) if (ini.value(key,-999).toInt()!=val) return false;
    return true;
}

bool suspendSubSeparators(const QString& path, const MovementPlan::Layout& before) {
    if (path.isEmpty() || path != activePath() || !QDir(path).exists()) return false;
    if (!ensureProfile(path)) return false;
    std::set<QString> seenHeaders;
    for (const auto& row:before) {
        if (row.kind!=Kind::Separator) continue;
        const auto mod=ModInfo::getByIndex(row.id);
        if (!mod || !mod->isSeparator() || !seenHeaders.insert(separatorId(mod)).second) return false;
    }
    const auto bytes = makeCheckpoint(before);
    if (bytes.isEmpty()) return false;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    file.setAtomicSyncRequired(true);
    if (file.contains(suspensionKey) || file.status() != QSettings::NoError) return false;
    file.setValue(suspensionKey, bytes);
    file.sync();
    QSettings readback(metadataPath(path), QSettings::IniFormat);
    const bool ok = file.status() == QSettings::NoError && readback.status() == QSettings::NoError &&
        readback.value(suspensionKey).toByteArray() == bytes;
    MO2_TRACE(QStringLiteral("suspension checkpoint saved=%1 rows=%2").arg(ok ? 1 : 0).arg(static_cast<qulonglong>(before.size())));
    return ok;
}

// A failed disable only added a marker. Remove it solely if it is still
// our checkpoint and the underlying fields still match the original tree.
bool rollbackSuspension(const QString& path, const Layout& before) {
    if (path.isEmpty() || path!=activePath()) return false;
    QSettings file(metadataPath(path),QSettings::IniFormat);
    file.setAtomicSyncRequired(true);
    file.sync();
    const auto bytes=makeCheckpoint(before);
    if (bytes.isEmpty() || file.status()!=QSettings::NoError ||
        file.value(suspensionKey).toByteArray()!=bytes) return false;
    for (const auto& row:before) {
        if (row.kind!=Kind::Separator) continue;
        const auto mod=ModInfo::getByIndex(row.id);
        bool depthOk=false, limitOk=false;
        const int depth=file.value(valueKey(mod,QStringLiteral("nest")),0).toInt(&depthOk);
        const int limit=file.value(valueKey(mod,QStringLiteral("ownershipSize041")),-1).toInt(&limitOk);
        if (!depthOk || !limitOk || depth!=row.depth || limit!=row.limit) return false;
    }
    if (path!=activePath()) return false;
    file.remove(suspensionKey);
    file.sync();
    return file.status()==QSettings::NoError && subSeparatorsEnabledForProfile(path);
}

bool recoverSuspendedState(const QString& path) {
    if (path.isEmpty() || path != activePath() || !QDir(path).exists()) return false;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    file.setAtomicSyncRequired(true);
    if (file.contains(suspensionKey)) return true;
    const auto bytes = file.value(recoveryKey).toByteArray();
    if (bytes.isEmpty()) return false;
    file.setValue(suspensionKey, bytes);
    file.sync();
    QSettings readback(metadataPath(path), QSettings::IniFormat);
    return file.status() == QSettings::NoError && readback.status() == QSettings::NoError &&
        readback.value(suspensionKey).toByteArray() == bytes;
}

std::optional<SuspensionResume> resumeSubSeparators(const QString& path, const Layout& rows) {
    if (path.isEmpty() || path != activePath() || migrationBlocked(path) || !QDir(path).exists()) return std::nullopt;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    file.setAtomicSyncRequired(true);
    const auto bytes = file.value(suspensionKey).toByteArray();
    if (bytes.isEmpty() || file.status() != QSettings::NoError) return std::nullopt;
    const auto mapped = mapCheckpoint(bytes, rows);
    if (!mapped) return std::nullopt;
    const auto planned = SuspensionPlan::reconcile(mapped->saved, mapped->current);
    if (!planned) return std::nullopt;
    MO2_TRACE(QStringLiteral("suspension plan exact_order=%1 profile=%2")
        .arg(MovementPlan::ids(mapped->saved)==MovementPlan::ids(mapped->current) ? 1 : 0).arg(path));
    SuspensionResume result{planned->layout, planned->restored, planned->flattened, planned->changedBlocks};
    std::map<QString, int> metadata;
    for (auto& row : result.expected) {
        row.id = mapped->nativeIds.at(row.id);
        if (row.kind != Kind::Separator) continue;
        const auto mod = ModInfo::getByIndex(row.id);
        if (!mod || !mod->isSeparator()) return std::nullopt;
        if (!metadata.emplace(valueKey(mod, QStringLiteral("nest")), row.depth).second ||
            !metadata.emplace(valueKey(mod, QStringLiteral("ownershipSize041")), row.limit).second)
            return std::nullopt;
    }
    // Commit the metadata and mode marker together. A verified backup remains
    // in the same profile and can re-suspend if native tree verification fails.
    if (path != activePath() || MovementPlan::ids(result.expected) != MovementPlan::ids(rows) ||
        !MovementPlan::owners(result.expected)) return std::nullopt;
    file.setValue(recoveryKey, bytes);
    for (const auto& [key, value] : metadata) file.setValue(key, value);
    file.remove(suspensionKey);
    file.sync();
    QSettings readback(metadataPath(path), QSettings::IniFormat);
    bool ok = file.status() == QSettings::NoError && readback.status() == QSettings::NoError &&
        !readback.contains(suspensionKey) && readback.value(recoveryKey).toByteArray() == bytes;
    for (const auto& [key, value] : metadata) {
        bool converted = false;
        const int observed = readback.value(key).toInt(&converted);
        if (!converted || observed != value) ok = false;
    }
    if (!ok) {
        // Restore the checkpoint without touching the MO2 priority list. If
        // readback failed, explicitly retain the original bytes for recovery.
        QSettings recovery(metadataPath(path), QSettings::IniFormat);
        recovery.setAtomicSyncRequired(true);
        recovery.setValue(suspensionKey, bytes);
        recovery.sync();
        MO2_TRACE(QStringLiteral("suspension resume metadata verification failed"));
        return std::nullopt;
    }
    MO2_TRACE(QStringLiteral("suspension resume metadata verified=1 restored=%1 flattened=%2 changed_blocks=%3")
        .arg(result.restored).arg(result.flattened).arg(result.changedBlocks));
    return result;
}

// MO2 2.5.2 registers the name and loads its settings before calling init().
// The public API cannot read settings of an unregistered legacy plugin.
// Read only the old keys from the active instance INI, then write through
// MO2's own API. Never rename/delete the legacy storage or profile metadata.
bool Settings::migratePluginIdentity(MOBase::IOrganizer& organizer) {
    const auto marker = QStringLiteral("essentialsIdentityMigration1");
    try {
        if (organizer.persistent(Plugin::NAME, marker, false).toBool()) {
            MO2_TRACE(QStringLiteral("IDENTITY migration already complete"));
            return true;
        }
        const auto* app = QCoreApplication::instance();
        const auto dataPath = app ? app->property("dataPath").toString() : QString();
        if (dataPath.isEmpty() || !QDir::isAbsolutePath(dataPath) || !QDir(dataPath).exists()) {
            MO2_TRACE(QStringLiteral("IDENTITY migration failed: invalid instance data path"));
            return false;
        }
        const auto iniPath = QDir(dataPath).filePath(QStringLiteral("ModOrganizer.ini"));
        const QFileInfo iniInfo(iniPath);
        if (iniInfo.exists() && (!iniInfo.isFile() || !iniInfo.isReadable())) {
            MO2_TRACE(QStringLiteral("IDENTITY migration failed: instance INI inaccessible"));
            return false;
        }
        QSettings legacy(iniPath, QSettings::IniFormat);
        const auto oldPrefix = QStringLiteral("Plugins/") + QString::fromLatin1(Plugin::METADATA_NAMESPACE) + QStringLiteral("/");
        const auto newPrefix = QStringLiteral("Plugins/") + QString::fromLatin1(Plugin::NAME) + QStringLiteral("/");
        const auto oldEnabledKey = QStringLiteral("PluginPersistance/") + QString::fromLatin1(Plugin::METADATA_NAMESPACE) + QStringLiteral("/enabled");
        QVariantMap pending;
        // Only known, currently registered keys. Existing new-name values win.
        for (const auto& setting : pluginSetting()) {
            if (legacy.contains(newPrefix + setting.key)) continue;
            auto value = legacy.value(oldPrefix + setting.key);
            if (!value.isValid()) continue;
            if (!value.convert(setting.defaultValue.metaType())) {
                MO2_TRACE(QStringLiteral("IDENTITY skipped invalid legacy key=%1").arg(setting.key));
                continue; // Match MO2's handling of an invalid saved preference.
            }
            pending.insert(setting.key, value);
        }
        QVariant enabled;
        if (!organizer.persistent(Plugin::NAME, QStringLiteral("enabled"), QVariant()).isValid()) {
            enabled = legacy.value(oldEnabledKey, legacy.value(oldPrefix + QStringLiteral("enabled")));
            if (enabled.isValid() && !enabled.convert(QMetaType::fromType<bool>())) enabled = QVariant();
        }
        if (legacy.status() != QSettings::NoError) {
            MO2_TRACE(QStringLiteral("IDENTITY migration failed: instance INI read error"));
            return false;
        }
        // All reads are complete before writes. Existing new-name keys win,
        // including previously copied keys; legacy values are never removed.
        for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
            organizer.setPluginSetting(Plugin::NAME, it.key(), it.value());
            if (organizer.pluginSetting(Plugin::NAME, it.key()) != it.value()) return false;
            MO2_TRACE(QStringLiteral("IDENTITY migrated key=%1").arg(it.key()));
        }
        if (enabled.isValid()) {
            organizer.setPersistent(Plugin::NAME, QStringLiteral("enabled"), enabled, true);
            if (organizer.persistent(Plugin::NAME, QStringLiteral("enabled"), QVariant()) != enabled) return false;
        }
        organizer.setPersistent(Plugin::NAME, marker, true, true);
        const bool complete = organizer.persistent(Plugin::NAME, marker, false).toBool();
        MO2_TRACE(QStringLiteral("IDENTITY migration complete=%1 preferences=%2 enabled_copied=%3 metadata_namespace_unchanged=1")
            .arg(complete ? 1 : 0).arg(pending.size()).arg(enabled.isValid() ? 1 : 0));
        return complete;
    } catch (...) {
        MO2_TRACE(QStringLiteral("IDENTITY migration failed: exception"));
        return false;
    }
}

Settings::Settings(MOBase::IOrganizer& organizer) : m_organizer(organizer) {
	organizer.onPluginEnabled([this](auto* plugin) {
		if (plugin->name() == Plugin::NAME) {
            MO2_TRACE(QStringLiteral("SETTING plugin_enabled=1"));
			pluginStateChanged(true);
        }
	});
	organizer.onPluginDisabled([this](auto* plugin) {
		if (plugin->name() == Plugin::NAME) {
            MO2_TRACE(QStringLiteral("SETTING plugin_enabled=0"));
			pluginStateChanged(false);
        }
	});
	organizer.onPluginSettingChanged([this](auto plugin, auto key, auto oldValue, auto newValue) {
		if (plugin == Plugin::NAME) {
            if (key == keys::subIndentation) m_cachedSubIndentation = -1;
            if (key == keys::mainFade) m_cachedMainFade = -1;
            if (key == keys::guideTransition) m_cachedGuideTransition = -1;
            if (key == keys::mainFadeRange) m_cachedMainFadeRange = -1;
            if (key == keys::mainFadeLength) m_cachedMainFadeLength = -1;
            if (key == keys::mainIdentifier) m_cachedMainIdentifier = -1;
            if (key == keys::guideColor) m_cachedGuideColor = -1;
            if (key == keys::guideThickness) m_cachedGuideThickness = -1;
            if (key == keys::visualGuides) m_cachedVisualGuides = -1;
            if (key == keys::adaptiveTransition) m_cachedAdaptiveTransition = -1;
            if (key == keys::hierarchyFadeRange) m_cachedHierarchyFadeRange = -1;
            if (key == keys::hierarchyFadeLength) m_cachedHierarchyFadeLength = -1;
            if (key == keys::adjacentBoundary) m_cachedAdjacentBoundary = -1;
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
            if (oldValue != newValue) {
                MO2_TRACE(QStringLiteral("SETTING changed key=%1 old=%2 new=%3")
                    .arg(key, oldValue.isValid() ? oldValue.toString() : QStringLiteral("<unset>"),
                        newValue.isValid() ? newValue.toString() : QStringLiteral("<unset>")));
            }
#endif
			settingChanged(key, oldValue, newValue);
        }
	});
}

boost::signals2::connection Settings::onPluginStateChanged(const std::function<Settings::pluginStateChanged_t>& func) {
	return pluginStateChanged.connect(func);
}

boost::signals2::connection Settings::onSettingChanged(const std::function<Settings::settingChanged_t>& func) {
	return settingChanged.connect(func);
}

bool Settings::pluginState() const { return m_organizer.isPluginEnabled(Plugin::NAME); }

// Capture configured values once MO2's UI is initialized, rather than reading
// settings before the host has finished loading them. No other plugins' settings
// or profile paths are logged. No setting reads or formatting in a Normal build.
void Settings::traceCurrentSettings() const {
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
    try {
        MO2_TRACE(QStringLiteral("SETTINGS startup begin plugin_enabled=%1 sub_separators_enabled=%2").arg(pluginState() ? 1 : 0).arg(subSeparatorsEnabled() ? 1 : 0));
        for (const auto* settingKey : {keys::alwaysShowSize,
            keys::detachmentOrdering, keys::separatorOwnership, keys::dragDropBehavior,
            keys::directSeparatorNesting, keys::maximumNestingDepth,
            keys::subIndentation, keys::adaptiveTransition, keys::hierarchyFadeRange,
            keys::hierarchyFadeLength, keys::adjacentBoundary, keys::visualGuides,
            keys::guideColor, keys::guideThickness, keys::guideTransition,
            keys::mainFadeRange, keys::mainFadeLength, keys::mainIdentifier,
            keys::collapseHotkey, keys::focusHotkey, keys::nestHotkey, keys::detachHotkey,
            keys::redoHotkey, keys::undoHotkey
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
            , keys::dragColorTransition
#endif
        }) {
            const auto keyText = QString::fromLatin1(settingKey);
            const auto storedValue = m_organizer.pluginSetting(Plugin::NAME, keyText);
            MO2_TRACE(QStringLiteral("SETTING startup key=%1 value=%2").arg(keyText,
                storedValue.isValid() ? storedValue.toString() : QStringLiteral("<unset>")));
        }
        MO2_TRACE(QStringLiteral("SETTING effective ownership=%1").arg(automaticAdoption() ?
            QStringLiteral("Automatic adoption") : QStringLiteral("Preserve ownership")));
        MO2_TRACE(QStringLiteral("SETTING effective extended_drag_color=%1 main_fade=%2")
            .arg(extendedDragColor() ? 1 : 0).arg(mainFade() ? 1 : 0));
        MO2_TRACE(QStringLiteral("SETTINGS startup end"));
    } catch (...) { /* A diagnostic settings read must not affect startup. */ }
#endif
}

QList<MOBase::PluginSetting> Settings::pluginSetting() {
    // Keep the existing preference keys stable across upgrades.
    return {
        {keys::alwaysShowSize, QObject::tr("Show the direct item count beside non-empty separator names."), false},
        {keys::detachmentOrdering, QObject::tr("Detachment Ordering: 0 Original Priority, 1 Detachment Sequence."), 1},
        {keys::separatorOwnership, QObject::tr("Separator group behavior: 0 Preserve membership, 1 Automatic adoption for eligible complete separator group moves."), 0},
        {keys::directSeparatorNesting, QObject::tr("Direct separator nesting: 0 Disabled, 1 Enabled. Only direct separator-on-header drops; ordinary mod drops, context menu and hotkeys are unaffected."), 0},
        {keys::maximumNestingDepth, QObject::tr("Maximum depth for new sub-separator nesting (1–5). Existing deeper branches and Undo/Redo are preserved."), 1},
        {keys::dragDropBehavior, QObject::tr("Detachment placement: 0 Above sub-separators, 1 Below sub-separators."), 1},
        {keys::subIndentation, QObject::tr("Additional sub-separator indentation in pixels (0–24)."), 12},
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
        {keys::dragColorTransition, QObject::tr("Experimental drag color transition: 0 Current, 1 Extended."), 0},
#endif
        {keys::adaptiveTransition, QObject::tr("Experimental Adaptive Transition: 0 Disabled, 1 Enabled."), 1},
        {keys::hierarchyFadeRange, QObject::tr("Hierarchy Unlimited fade range (0-100 percent)."), 40},
        {keys::hierarchyFadeLength, QObject::tr("Hierarchy fade length: 1 = 25 px, 2 = 50 px, 3 = 75 px, 4 = 100 px, 5 = Unlimited, 6 = 150 px, 7 = 200 px, 8 = Off."), 5},
        {keys::adjacentBoundary, QObject::tr("Adjacent Sub-Separator Boundary (Combined guides): 0 None, 1 Short, 2 Medium, 3 Full, 4 Adaptive."), 4},
        {keys::visualGuides, QObject::tr("Sub-Separator Visual Guides: 0 None, 1 Boundary Lines, 2 Hierarchy Guides, 3 Combined."), 0},
        {keys::guideColor, QObject::tr("Guide Color: 0 Automatic, 1 White, 2 Black."), 0},
        {keys::guideThickness, QObject::tr("Guide Thickness: 1 = 1 px, 2 = 1.25 px, 3 = 1.5 px, 4 = 2 px."), 1},
        {keys::guideTransition, QObject::tr("Separator guide transition: 0 Original, 1 Angular bevel, 2 Smooth curve."), 2},
        {keys::mainFadeRange, QObject::tr("Main Unlimited fade range (0-100 percent)."), 40},
        {keys::mainFadeLength, QObject::tr("Main separator fade length: 1 = 25 px, 2 = 50 px, 3 = 75 px, 4 = 100 px, 5 = Unlimited, 6 = 150 px, 7 = 200 px, 8 = Off."), 5},
        {keys::mainIdentifier, QObject::tr("Main separator identifier: 0 Standard, 1 Double Chevron, 2 Horizontal Cap, 3 Combined."), 0},
        {keys::collapseHotkey, QObject::tr("Collapse all separators."), QString("G")},
        {keys::focusHotkey, QObject::tr("Collapse other separators."), QString("Shift+G")},
        {keys::nestHotkey, QObject::tr("Nest Under Previous Separator (Qt key sequence)."), QString("Ctrl+Alt+S")},
        {keys::detachHotkey, QObject::tr("Detach with Mods (Qt key sequence)."), QString("Ctrl+Alt+D")},
        {keys::redoHotkey, QObject::tr("Redo last recorded action."), QString("Ctrl+R")},
        {keys::undoHotkey, QObject::tr("Undo last recorded action."), QString("Ctrl+Z")},
    };
}

int Settings::guideTransition() const {
    if (m_cachedGuideTransition < 0) {
        const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::guideTransition);
        m_cachedGuideTransition = value.isValid() ? std::clamp(value.toInt(), 0, 2) : 2;
    }
    return m_cachedGuideTransition;
}
int Settings::mainFadeRange() const {
    if (m_cachedMainFadeRange < 0) {
        const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::mainFadeRange);
        m_cachedMainFadeRange = value.isValid() ? std::clamp(value.toInt(), 0, 100) : 40;
    }
    return m_cachedMainFadeRange;
}
int Settings::mainFadeLength() const {
    if (m_cachedMainFadeLength < 0) {
        const int value = m_organizer.pluginSetting(Plugin::NAME, keys::mainFadeLength).toInt();
        m_cachedMainFadeLength = value >= 1 && value <= 8 ? value : 5;
    }
    switch (m_cachedMainFadeLength) {
        case 8: return -1;
        case 5: return 0;
        case 6: return 150;
        case 7: return 200;
        default: return m_cachedMainFadeLength * 25;
    }
}
bool Settings::extendedDragColor() const {
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
    return m_organizer.pluginSetting(Plugin::NAME, keys::dragColorTransition).toInt() == 1;
#else
    return false; // Current, regardless of any previously stored experimental value.
#endif
}
bool Settings::adaptiveTransition() const {
    if (m_cachedAdaptiveTransition < 0) m_cachedAdaptiveTransition = m_organizer.pluginSetting(Plugin::NAME, keys::adaptiveTransition).toInt() == 1 ? 1 : 0;
    return m_cachedAdaptiveTransition == 1;
}
int Settings::hierarchyFadeRange() const {
    if (m_cachedHierarchyFadeRange < 0) {
        const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::hierarchyFadeRange);
        m_cachedHierarchyFadeRange = value.isValid() ? std::clamp(value.toInt(), 0, 100) : 40;
    }
    return m_cachedHierarchyFadeRange;
}
int Settings::hierarchyFadeLength() const {
    if (m_cachedHierarchyFadeLength < 0) {
        const int value = m_organizer.pluginSetting(Plugin::NAME, keys::hierarchyFadeLength).toInt();
        m_cachedHierarchyFadeLength = value >= 1 && value <= 8 ? value : 5;
    }
    switch (m_cachedHierarchyFadeLength) {
        case 8: return -1;
        case 5: return 0;
        case 6: return 150;
        case 7: return 200;
        default: return m_cachedHierarchyFadeLength * 25;
    }
}
int Settings::mainIdentifier() const {
    if (m_cachedMainIdentifier < 0) m_cachedMainIdentifier = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::mainIdentifier).toInt(), 0, 3);
    return m_cachedMainIdentifier;
}
bool Settings::mainFade() const { return true; }
QString Settings::collapseHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::collapseHotkey).toString(); }
QString Settings::focusHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::focusHotkey).toString(); }
QString Settings::nestHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::nestHotkey).toString(); }
QString Settings::detachHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::detachHotkey).toString(); }
QString Settings::undoHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::undoHotkey).toString(); }
QString Settings::redoHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::redoHotkey).toString(); }


bool Settings::alwaysShowSize() const {
	return m_organizer.pluginSetting(Plugin::NAME, keys::alwaysShowSize).toBool();
}
int Settings::adjacentBoundary() const {
    if (m_cachedAdjacentBoundary < 0)
        m_cachedAdjacentBoundary = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::adjacentBoundary).toInt(), 0, 4);
    return m_cachedAdjacentBoundary;
}

int Settings::visualGuides() const { if (m_cachedVisualGuides < 0) m_cachedVisualGuides = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::visualGuides).toInt(), 0, 3); return m_cachedVisualGuides; }
int Settings::guideColor() const { if (m_cachedGuideColor < 0) m_cachedGuideColor = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::guideColor).toInt(), 0, 2); return m_cachedGuideColor; }
double Settings::guideThickness() const {
    constexpr double widths[] = {1.0, 1.25, 1.5, 2.0};
    if (m_cachedGuideThickness < 0) m_cachedGuideThickness = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::guideThickness).toInt(), 1, 4);
    return widths[m_cachedGuideThickness - 1];
}
int Settings::subIndentation() const {
    if (m_cachedSubIndentation < 0) m_cachedSubIndentation = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::subIndentation).toInt(), 0, 24);
    return m_cachedSubIndentation;
}
int Settings::dragDropBehavior() const {
	return m_organizer.pluginSetting(Plugin::NAME, keys::dragDropBehavior).toInt() == 1 ? 1 : 0;
}

bool Settings::automaticAdoption() const {
    const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::separatorOwnership);
    return value.isValid() && value.toInt() == 1;
}

int Settings::maximumNestingDepth() const {
    const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::maximumNestingDepth);
    return value.isValid() ? std::clamp(value.toInt(), 1, static_cast<int>(Hierarchy::liveDepth)) : 1;
}

bool Settings::subSeparatorsEnabled() const { return subSeparatorsEnabledForProfile(activePath()); }

bool Settings::directSeparatorNesting() const {
    if (!subSeparatorsEnabled()) return false;
    const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::directSeparatorNesting);
    return value.isValid() && value.toInt() == 1;
}

int Settings::detachmentOrdering() const {
    return m_organizer.pluginSetting(Plugin::NAME, keys::detachmentOrdering).toInt() == 1 ? 1 : 0;
}

static Settings* s_instance;

Settings& Settings::init(MOBase::IOrganizer& organizer) {
	if (!s_instance) {
		s_instance = new Settings(organizer);
	} else if (&s_instance->m_organizer != &organizer) {
		delete s_instance;
		s_instance = new Settings(organizer);
	}
	return *s_instance;
}

Settings& Settings::instance() {
	assert(s_instance);
	return *s_instance;
}

} // namespace SubSeparator
