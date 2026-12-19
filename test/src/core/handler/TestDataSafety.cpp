#include "Common.hpp"
#include "core/handler/ConfigDataSafety.hpp"
#include "core/handler/PersistenceTransaction.hpp"
#include "core/kernel/GeoRulesUpdater.hpp"
#include "components/geosite/QvGeositeReader.hpp"
#include "v2ray_geosite.pb.h"
#include "utils/QvHelpers.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <optional>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

using Qv2ray::common::JsonObjectFileStatus;
using namespace Qv2ray::core::handler::data_safety;

namespace
{
    QByteArray sha256(const QByteArray &data)
    {
        return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
    }

    void writeBytes(const QString &path, const QByteArray &data)
    {
        REQUIRE(QDir().mkpath(QFileInfo(path).dir().path()));
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        REQUIRE(file.write(data) == data.size());
    }

    void stageJournal(const QString &root, const QString &phase, const QList<QString> &targets, const QList<std::optional<QByteArray>> &oldPayloads,
                      const QList<std::optional<QByteArray>> &newPayloads, PersistenceScope scope = PersistenceScope::Configuration)
    {
        REQUIRE(targets.size() == oldPayloads.size());
        REQUIRE(targets.size() == newPayloads.size());

        const auto journal = PersistenceTransactionDirectory(root, scope);
        QJsonArray entries;
        for (int i = 0; i < targets.size(); ++i)
        {
            QJsonObject entry;
            entry["target"] = targets[i];
            entry["oldExists"] = oldPayloads[i].has_value();
            entry["newExists"] = newPayloads[i].has_value();
            if (oldPayloads[i].has_value())
            {
                const auto payload = *oldPayloads[i];
                writeBytes(QDir(journal).filePath(QStringLiteral("old/%1.bin").arg(i)), payload);
                entry["oldSha256"] = QString::fromLatin1(sha256(payload));
            }
            if (newPayloads[i].has_value())
            {
                const auto payload = *newPayloads[i];
                writeBytes(QDir(journal).filePath(QStringLiteral("new/%1.bin").arg(i)), payload);
                entry["newSha256"] = QString::fromLatin1(sha256(payload));
            }
            entries.append(entry);
        }

        QJsonObject manifest;
        manifest["version"] = 1;
        manifest["phase"] = phase;
        manifest["entries"] = entries;
        writeBytes(QDir(journal).filePath("manifest.json"), QJsonDocument(manifest).toJson(QJsonDocument::Compact));
    }
} // namespace

TEST_CASE("Atomic text writes report success and failure truthfully")
{
    QTemporaryDir temporaryRoot;
    REQUIRE(temporaryRoot.isValid());

    const auto output = QDir(temporaryRoot.path()).filePath("nested/config.json");
    REQUIRE(StringToFile("{\"ok\":true}", output));
    REQUIRE(QFile::exists(output));
    REQUIRE(StringFromFile(output) == "{\"ok\":true}");

    const auto directoryTarget = QDir(temporaryRoot.path()).filePath("directory-target");
    REQUIRE(QDir().mkpath(directoryTarget));
    REQUIRE_FALSE(StringToFile("must fail", directoryTarget));
}

TEST_CASE("Text files preserve UTF-8 and recover from malformed input")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const auto path = QDir(root.path()).filePath(QStringLiteral("配置.json"));
    const auto content = QStringLiteral("{\"name\":\"连接\"}");
    writeBytes(path, QByteArray::fromHex("efbbbf") + content.toUtf8());
    REQUIRE(StringFromFile(path) == content);

    const auto malformed = QByteArray("truncated ") + QByteArray::fromHex("e4b8");
    writeBytes(path, malformed);
    REQUIRE(StringFromFile(path) == QString::fromUtf8(malformed));
}

TEST_CASE("Strict JSON object reads distinguish missing invalid and valid metadata")
{
    QTemporaryDir temporaryRoot;
    REQUIRE(temporaryRoot.isValid());

    const auto missing = QDir(temporaryRoot.path()).filePath("missing.json");
    REQUIRE(ReadJsonObjectFile(missing).status == JsonObjectFileStatus::Missing);

    const auto invalid = QDir(temporaryRoot.path()).filePath("invalid.json");
    REQUIRE(StringToFile("{ invalid json", invalid));
    const auto invalidResult = ReadJsonObjectFile(invalid);
    REQUIRE(invalidResult.status == JsonObjectFileStatus::Invalid);
    REQUIRE_FALSE(invalidResult.error.isEmpty());

    const auto arrayRoot = QDir(temporaryRoot.path()).filePath("array.json");
    REQUIRE(StringToFile("[]", arrayRoot));
    REQUIRE(ReadJsonObjectFile(arrayRoot).status == JsonObjectFileStatus::Invalid);

    const auto valid = QDir(temporaryRoot.path()).filePath("valid.json");
    REQUIRE(StringToFile("{\"connection\":{\"name\":\"kept\"}}", valid));
    const auto validResult = ReadJsonObjectFile(valid);
    REQUIRE(validResult.status == JsonObjectFileStatus::Valid);
    REQUIRE(validResult.object.value("connection").toObject().value("name").toString() == "kept");
}

TEST_CASE("Subscription filters combine inclusion and exclusion without treating blanks as matches")
{
    const auto relation = GENERATE(RELATION_AND, RELATION_OR);
    SubscriptionConfigObject options;
    options.IncludeKeywords = { " A ", "B", " " };
    options.ExcludeKeywords = { "X", "Y" };
    options.IncludeRelation = options.ExcludeRelation = relation;
    const QList<std::pair<QString, int>> entries{ { "ABX", 1 }, { "ABXY", 2 }, { "B", 3 } };
    const auto selected = FilterSubscription(entries, options);
    REQUIRE(selected.size() == 1);
    REQUIRE(selected.first().second == (relation == RELATION_AND ? 1 : 3));
}

TEST_CASE("Subscription membership removes unmatched nodes only after confirmation")
{
    const auto confirmed = GENERATE(false, true);
    CAPTURE(confirmed);
    const ConnectionId a{ "a" };
    const ConnectionId b{ "b" };
    const ConnectionId c{ "c" };

    const auto delta = BuildSubscriptionMembership({ a, b }, { a, c }, confirmed);
    const auto expectedConnections = confirmed ? QList<ConnectionId>{ a, c } : QList<ConnectionId>{ a, c, b };
    const auto expectedRemoved = confirmed ? QList<ConnectionId>{ b } : QList<ConnectionId>{};
    REQUIRE(delta.finalConnections == expectedConnections);
    REQUIRE((delta.added == QList<ConnectionId>{ c }));
    REQUIRE(delta.removed == expectedRemoved);
}

TEST_CASE("Persistence transaction commits writes and deletes as one unit")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());

    const auto connections = QDir(root.path()).filePath("connections.json");
    const auto groups = QDir(root.path()).filePath("groups.json");
    const auto connectionRoot = QDir(root.path()).filePath("connections/a.json");
    const auto obsoleteRoot = QDir(root.path()).filePath("connections/obsolete.json");
    writeBytes(connections, "old-connections");
    writeBytes(groups, "old-groups");
    writeBytes(connectionRoot, "old-root");
    writeBytes(obsoleteRoot, "obsolete-root");

    const auto result = CommitPersistenceTransaction(
        root.path(), { PersistenceFileMutation::Write(connectionRoot, "new-root"), PersistenceFileMutation::Write(connections, "new-connections"),
                       PersistenceFileMutation::Write(groups, "new-groups"), PersistenceFileMutation::Delete(obsoleteRoot) });

    REQUIRE(result.committed);
    REQUIRE(result.recoveryComplete);
    REQUIRE(StringFromFile(connections) == "new-connections");
    REQUIRE(StringFromFile(groups) == "new-groups");
    REQUIRE(StringFromFile(connectionRoot) == "new-root");
    REQUIRE_FALSE(QFile::exists(obsoleteRoot));
    REQUIRE_FALSE(QDir(PersistenceTransactionDirectory(root.path())).exists());
}

TEST_CASE("Crash recovery rolls prepared transactions back and committed transactions forward")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());

    const QStringList targets{ "connections/a.json", "connections.json", "groups.json", "connections/removed.json" };
    const QList<std::optional<QByteArray>> oldPayloads{ QByteArray("old-root"), QByteArray("old-connections"), QByteArray("old-groups"),
                                                       QByteArray("old-removed") };
    const QList<std::optional<QByteArray>> newPayloads{ QByteArray("new-root"), QByteArray("new-connections"), QByteArray("new-groups"), std::nullopt };
    const bool committed = GENERATE(false, true);
    stageJournal(root.path(), committed ? "committed" : "prepared", targets, oldPayloads, newPayloads);

    writeBytes(QDir(root.path()).filePath(targets[0]), "new-root");
    writeBytes(QDir(root.path()).filePath(targets[1]), committed ? "old-connections" : "new-connections");
    if (committed)
    {
        writeBytes(QDir(root.path()).filePath(targets[2]), "old-groups");
        writeBytes(QDir(root.path()).filePath(targets[3]), "old-removed");
    }
    const auto recovery = RecoverPersistenceTransaction(root.path());
    REQUIRE(recovery.action == (committed ? PersistenceRecoveryAction::RolledForward : PersistenceRecoveryAction::RolledBack));
    const auto &expected = committed ? newPayloads : oldPayloads;
    for (int i = 0; i < targets.size(); ++i)
    {
        const auto path = QDir(root.path()).filePath(targets[i]);
        if (expected[i])
            REQUIRE(StringFromFile(path).toUtf8() == *expected[i]);
        else
            REQUIRE_FALSE(QFile::exists(path));
    }
    REQUIRE_FALSE(QDir(PersistenceTransactionDirectory(root.path())).exists());
}

TEST_CASE("Prepared persistence journal removes a newly created target during rollback")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());

    const QStringList targets{ "connections/new-node.json", "connections.json", "groups.json" };
    const QList<std::optional<QByteArray>> oldPayloads{ std::nullopt, QByteArray("old-connections"), QByteArray("old-groups") };
    const QList<std::optional<QByteArray>> newPayloads{ QByteArray("new-node"), QByteArray("new-connections"), QByteArray("new-groups") };
    stageJournal(root.path(), "prepared", targets, oldPayloads, newPayloads);

    writeBytes(QDir(root.path()).filePath(targets[0]), "new-node");
    writeBytes(QDir(root.path()).filePath(targets[1]), "new-connections");
    writeBytes(QDir(root.path()).filePath(targets[2]), "old-groups");

    const auto recovery = RecoverPersistenceTransaction(root.path());
    REQUIRE(recovery.action == PersistenceRecoveryAction::RolledBack);
    REQUIRE_FALSE(QFile::exists(QDir(root.path()).filePath(targets[0])));
    REQUIRE(StringFromFile(QDir(root.path()).filePath(targets[1])) == "old-connections");
    REQUIRE(StringFromFile(QDir(root.path()).filePath(targets[2])) == "old-groups");
    REQUIRE_FALSE(QDir(PersistenceTransactionDirectory(root.path())).exists());
}

TEST_CASE("Geo autocomplete refreshes replaced files while keeping Protobuf available")
{
    using namespace Qv2ray::components::geosite;
    using namespace v2ray::core::app::router;
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const QDir assets(directory.path());
    const auto write = [&](const QString &name, const std::string &bytes) {
        QFile file(assets.filePath(name));
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.write(bytes.data(), bytes.size()) == qint64(bytes.size()));
    };

    GeoSiteList site;
    site.add_entry()->set_country_code("OLD");
    write("geosite.dat", site.SerializeAsString());
    REQUIRE(ReadGeoTags(directory.path(), GeoRuleKind::Domains) == QStringList{ "old" });

    GeoIPList ip;
    auto *entry = ip.add_entry();
    entry->set_country_code("PRIVATE");
    entry->add_cidr()->set_ip(std::string("\x0a\x00\x00\x00", 4));
    write("geoip.dat", ip.SerializeAsString());
    REQUIRE(ReadGeoTags(directory.path(), GeoRuleKind::Addresses) == QStringList{ "private" });
    REQUIRE(GeoSiteList::descriptor()->name() == "GeoSiteList");

    site.mutable_entry(0)->set_country_code("CHANGED");
    write("geosite.dat", site.SerializeAsString());
    REQUIRE(ReadGeoTags(directory.path(), GeoRuleKind::Domains) == QStringList{ "changed" });
    site.mutable_entry(0)->set_country_code("RENEWED");
    write("geosite.dat", site.SerializeAsString());
    InvalidateGeoTagCache(directory.path());
    REQUIRE(ReadGeoTags(directory.path(), GeoRuleKind::Domains) == QStringList{ "renewed" });
}

TEST_CASE("Interrupted Geo rules updates recover without touching the configuration journal")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const auto path = QDir(root.path()).filePath("geoip.dat");
    const auto configurationJournal = PersistenceTransactionDirectory(root.path());
    REQUIRE(QDir().mkpath(configurationJournal));
    stageJournal(root.path(), "prepared", { "geoip.dat" }, { QByteArray("original") }, { QByteArray("uncommitted") },
                 PersistenceScope::GeoRules);
    writeBytes(path, "uncommitted");

    REQUIRE_FALSE(Qv2ray::core::kernel::RecoverGeoRulesUpdate(root.path()));
    REQUIRE(StringFromFile(path) == "original");
    REQUIRE(QDir(configurationJournal).exists());
    REQUIRE_FALSE(QDir(PersistenceTransactionDirectory(root.path(), PersistenceScope::GeoRules)).exists());
}

TEST_CASE("Recovery fails closed before applying a corrupt staged payload")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());

    const QStringList targets{ "connections.json", "groups.json" };
    const QList<std::optional<QByteArray>> oldPayloads{ QByteArray("old-connections"), QByteArray("old-groups") };
    const QList<std::optional<QByteArray>> newPayloads{ QByteArray("new-connections"), QByteArray("new-groups") };
    stageJournal(root.path(), "committed", targets, oldPayloads, newPayloads);
    writeBytes(QDir(root.path()).filePath(targets[0]), "mixed-connections");
    writeBytes(QDir(root.path()).filePath(targets[1]), "mixed-groups");
    writeBytes(QDir(PersistenceTransactionDirectory(root.path())).filePath("new/1.bin"), "corrupt");

    const auto recovery = RecoverPersistenceTransaction(root.path());
    REQUIRE(recovery.action == PersistenceRecoveryAction::Failed);
    REQUIRE(StringFromFile(QDir(root.path()).filePath(targets[0])) == "mixed-connections");
    REQUIRE(StringFromFile(QDir(root.path()).filePath(targets[1])) == "mixed-groups");
    REQUIRE(QDir(PersistenceTransactionDirectory(root.path())).exists());
}

TEST_CASE("Recovery rejects journal targets outside the configuration root")
{
    QTemporaryDir parent;
    REQUIRE(parent.isValid());
    const auto root = QDir(parent.path()).filePath("config");
    REQUIRE(QDir().mkpath(root));
    const auto outside = QDir(parent.path()).filePath("outside.json");
    writeBytes(outside, "untouched");

    stageJournal(root, "committed", { "../outside.json" }, { QByteArray("untouched") }, { QByteArray("attacker") });
    const auto recovery = RecoverPersistenceTransaction(root);

    REQUIRE(recovery.action == PersistenceRecoveryAction::Failed);
    REQUIRE(StringFromFile(outside) == "untouched");
}

TEST_CASE("Pre-manifest staging is discarded without touching user files")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const auto target = QDir(root.path()).filePath("connections.json");
    writeBytes(target, "authoritative");
    writeBytes(QDir(PersistenceTransactionDirectory(root.path())).filePath("new/0.bin"), "staged-only");

    const auto recovery = RecoverPersistenceTransaction(root.path());
    REQUIRE(recovery.action == PersistenceRecoveryAction::Clean);
    REQUIRE(StringFromFile(target) == "authoritative");
    REQUIRE_FALSE(QDir(PersistenceTransactionDirectory(root.path())).exists());
}

TEST_CASE("Geo version lookup verifies all three installed files before displaying versions")
{
    using Qv2ray::core::kernel::GeoRulesUpdater;
    QvTestApplication app;
    QTemporaryDir root;
    REQUIRE(root.isValid());
    QJsonObject manifest{ { "geo_rules_version", "202612010000" }, { "geo_cn_private_version", "202612020000" } };
    const QMap<QString, QString> files{ { "geoip.dat", "geoip_sha256" }, { "geosite.dat", "geosite_sha256" },
                                        { "geoip-only-cn-private.dat", "geoip_cn_private_sha256" } };
    for (const auto &[file, key] : files.asKeyValueRange())
    {
        writeBytes(root.filePath(file), file.toUtf8());
        manifest[key] = QString::fromLatin1(sha256(file.toUtf8()));
    }
    writeBytes(root.filePath("release-manifest.json"), QJsonDocument(manifest).toJson());
    const auto versions = GeoRulesUpdater::InstalledVersions(root.path()).result();
    CHECK(versions.full == "202612010000");
    CHECK(versions.cnPrivate == "202612020000");
    writeBytes(root.filePath("geosite.dat"), "different");
    CHECK(GeoRulesUpdater::InstalledVersions(root.path()).result().full.isEmpty());
}
