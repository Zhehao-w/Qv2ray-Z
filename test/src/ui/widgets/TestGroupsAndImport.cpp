#include "UiTestFixture.hpp"
#include "ui/widgets/windows/w_GroupManager.hpp"
#include "ui/widgets/windows/w_ImportConfig.hpp"
#include "ui/widgets/models/ConnectionModelHelper.hpp"

using namespace UiTest;

TEST_CASE("A failed group save keeps the draft out of the runtime configuration")
{
    enum Failure
    {
        DamagedStorageMouse,
        DamagedStorageProgrammatic,
        WriteFailureRetry,
        WriteFailureCancel,
        InvalidDNS,
    };
    const auto failure = GENERATE(DamagedStorageMouse, DamagedStorageProgrammatic, WriteFailureRetry, WriteFailureCancel, InvalidDNS);
    CAPTURE(failure);
    const bool damagedStorage = failure == DamagedStorageMouse || failure == DamagedStorageProgrammatic;
    const bool writeFailure = failure == WriteFailureRetry || failure == WriteFailureCancel;
    Fixture fixture(damagedStorage ? QByteArray("{broken") : QByteArray());
    REQUIRE(ConnectionManager->CreateGroup("second", false) != NullGroupId);
    GroupManager manager;
    manager.show();
    application->processEvents();

    auto *list = Child<QListWidget>(manager, "groupList");
    auto *previous = list->currentItem();
    auto *target = list->item(list->row(previous) == 0 ? 1 : 0);
    const auto previousId = GroupId{ previous->data(Qt::UserRole).toString() };
    const auto routeId = ConnectionManager->GetGroupRoutingId(previousId);
    const auto path = application->ConfigPath + "routes.json";
    EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "pending-tag");
    if (writeFailure)
    {
        EditLine(Child<QLineEdit>(manager, "groupNameTxt"), "pending-name");
        REQUIRE(QDir().mkpath(path));
    }
    if (failure == InvalidDNS)
    {
        Child<QGroupBox>(manager, "dnsSettingsGB")->setChecked(true);
        EditLine(Child<QLineEdit>(manager, "dnsClientIPTxt"), "not-an-ip");
    }

    application->modalWarnings = true;
    if (failure == DamagedStorageProgrammatic)
        list->setCurrentItem(target);
    else
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualItemRect(target).center());
    application->processEvents();

    REQUIRE(application->warnings == 1);
    REQUIRE(list->currentItem() == previous);
    REQUIRE(list->selectedItems() == QList<QListWidgetItem *>{ previous });
    if (writeFailure)
    {
        REQUIRE(GetDisplayName(previousId) != "pending-name");
        REQUIRE_FALSE(StringFromFile(application->ConfigPath + "groups.json").contains("pending-name"));
    }
    else
        REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == GetDisplayName(previousId));
    REQUIRE(Child<QLineEdit>(manager, "dnsTagTxt")->text() == "pending-tag");
    REQUIRE(RouteManager->GetGroupSettings(routeId).dnsConfig.tag.isEmpty());

    if (damagedStorage)
    {
        EditLine(Child<QLineEdit>(manager, "groupNameTxt"), "correct-group");
        REQUIRE(GetDisplayName(previousId) != "correct-group");
        REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == "correct-group");
        REQUIRE(GetDisplayName(GroupId{ target->data(Qt::UserRole).toString() }) != "correct-group");
        REQUIRE(StringFromFile(path) == "{broken");
    }
    if (writeFailure)
    {
        REQUIRE(QDir().rmdir(path));
        if (failure == WriteFailureRetry)
        {
            list->setCurrentItem(target);
            REQUIRE(list->currentItem() == target);
            REQUIRE(application->warnings == 1);
            const auto savedId = ConnectionManager->GetGroupRoutingId(previousId);
            REQUIRE(savedId != NullRoutingId);
            REQUIRE(RouteManager->GetGroupSettings(savedId).dnsConfig.tag == "pending-tag");
            REQUIRE(StringFromFile(application->ConfigPath + "groups.json").contains(savedId.toString()));
            REQUIRE(QFile::exists(path));
        }
        else
        {
            manager.reject();
            delete RouteManager;
            RouteManager = nullptr;
            REQUIRE_FALSE(QFile::exists(path));
        }
    }
    if (failure == InvalidDNS)
    {
        REQUIRE(application->warning.contains("Client IP"));
        REQUIRE_FALSE(QFile::exists(path));
    }
}

TEST_CASE("Successful mouse group switch loads once and clears old DNS host rows")
{
    Fixture fixture;
    const auto second = ConnectionManager->CreateGroup("second", false);
    REQUIRE(second != NullGroupId);
    INFO("Creating the group dialog");
    GroupManager manager;
    INFO("Group dialog constructed; showing it");
    manager.show();
    INFO("Group dialog shown; processing pending events");
    application->processEvents();
    auto *list = Child<QListWidget>(manager, "groupList");
    auto *previous = list->currentItem();
    const auto previousId = GroupId{ previous->data(Qt::UserRole).toString() };
    DNSObject dns;
    dns.hosts["old.example"] = "127.0.0.1";
    auto *dnsWidget = manager.findChild<DnsSettingsWidget *>();
    REQUIRE(dnsWidget);
    dnsWidget->SetDNSObject(dns, {});
    QListWidgetItem *target = nullptr;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i) != previous)
            target = list->item(i);
    REQUIRE(target);
    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualItemRect(target).center());
    REQUIRE(application->warnings == 0);
    REQUIRE(list->currentItem() == target);
    REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == target->text());
    REQUIRE(dnsWidget->GetDNSObject().first.hosts.isEmpty());
    REQUIRE(Child<QTableWidget>(manager, "staticResolvedDomainsTable")->rowCount() == 0);
    REQUIRE(std::get<1>(RouteManager->GetDNSSettings(ConnectionManager->GetGroupRoutingId(previousId))).hosts == dns.hosts);
    REQUIRE(QFile::exists(application->ConfigPath + "routes.json"));
}

TEST_CASE("Group DNS retains raw settings on disk and in the runtime config")
{
    const auto edit = GENERATE(false, true);
    const QJsonObject original{
        { "overrideDNS", true },
        { "dnsConfig", QJsonObject{ { "hosts", QJsonObject{ { "array.example", QJsonArray{ "1.1.1.1", "8.8.8.8" } } } },
                                    { "servers", QJsonArray{
                                         QJsonObject{ { "address", "1.1.1.1" }, { "domains", QJsonArray{ "domain:one.example" } }, { "skipFallback", true } },
                                         QJsonObject{ { "address", "8.8.8.8" }, { "domains", QJsonArray{ "domain:inactive.example" } } },
                                     } },
                                    { "futureDns", true } } },
        { "futureGroup", QJsonObject{ { "keep", true } } },
        { "routeConfig", QJsonObject{ { "domainStrategy", "AsIs" }, { "futureRoute", true } } },
    };
    Fixture fixture(QJsonDocument(QJsonObject{ { "test-route", original }, { "opaque-root", QJsonArray{ 1, 2 } } }).toJson());
    const GroupRoutingId id{ "test-route" };
    auto settings = RouteManager->GetGroupSettings(id);
    if (edit)
        settings.dnsConfig.tag = "changed";
    REQUIRE(RouteManager->SaveGroupSettings(id, settings));
    const auto saved = JsonFromString(StringFromFile(application->ConfigPath + "routes.json"));
    auto expected = original;
    if (edit)
    {
        auto object = expected.value("dnsConfig").toObject();
        object["tag"] = "changed";
        expected["dnsConfig"] = object;
    }
    REQUIRE(saved.value("test-route") == expected);
    const QJsonArray opaque{ 1, 2 };
    REQUIRE(saved.value("opaque-root") == opaque);

    auto root = ComplexRoot();
    root.remove("dns");
    const auto effective = RouteManager->GenerateFinalConfig(root, id, false);
    auto expectedDNS = expected.value("dnsConfig").toObject();
    auto servers = expectedDNS.value("servers").toArray();
    servers[1] = QJsonValue("8.8.8.8");
    expectedDNS["servers"] = servers;
    REQUIRE(effective.value("dns") == expectedDNS);
    REQUIRE(effective.value("fakedns") == root.value("fakedns"));
}

TEST_CASE("Group export rejects damaged route dependencies before any file dialog or file write")
{
    const auto count = GENERATE(1, 2);
    Fixture fixture("{broken");
    const CONFIGROOT root(QJsonObject{ { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } } });
    for (int i = 0; i < count; ++i)
        REQUIRE_FALSE(ConnectionManager->CreateConnection(root, QStringLiteral("export-%1").arg(i)).isEmpty());
    GroupManager manager;
    auto *table = Child<QTableWidget>(manager, "connectionsTable");
    for (int i = 0; i < table->rowCount(); ++i)
        for (int col = 0; col < table->columnCount(); ++col)
            table->item(i, col)->setSelected(true);
    REQUIRE(QMetaObject::invokeMethod(&manager, "onRCMExportConnectionTriggered", Qt::DirectConnection));
    REQUIRE(application->warnings == 1);
    REQUIRE(application->warning.contains("routes.json"));
    REQUIRE(StringFromFile(application->ConfigPath + "routes.json") == "{broken");
}

TEST_CASE("Group deletion honors cancel, keep and permanent removal without saving pending drafts")
{
    const auto role = GENERATE(QMessageBox::RejectRole, QMessageBox::AcceptRole, QMessageBox::DestructiveRole);
    Fixture fixture("{}");
    const auto second = ConnectionManager->CreateGroup("second", false);
    const auto pair = ConnectionManager->CreateConnection(ComplexRoot(), "node", second);
    REQUIRE_FALSE(pair.isEmpty());
    GroupManager manager;
    auto list = Child<QListWidget>(manager, "groupList");
    list->setCurrentItem(list->findItems("second", Qt::MatchExactly).first());
    const auto before = StringFromFile(application->ConfigPath + "routes.json");
    EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "uncommitted-tag");
    bool clicked = false;
    QTimer::singleShot(0, &manager, [&] {
        if (auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
        {
            for (auto button : box->buttons())
                if (box->buttonRole(button) == role)
                {
                    clicked = true;
                    button->click();
                    return;
                }
            box->reject();
        }
    });
    REQUIRE(QMetaObject::invokeMethod(&manager, "on_removeGroupButton_clicked", Qt::DirectConnection));
    REQUIRE(clicked);
    REQUIRE(application->warnings == 0);
    REQUIRE(ConnectionManager->IsValidId(second) == (role == QMessageBox::RejectRole));
    REQUIRE(ConnectionManager->IsValidId(pair.connectionId) == (role != QMessageBox::DestructiveRole));
    REQUIRE(ConnectionManager->GetConnections(DefaultGroupId).contains(pair.connectionId) == (role == QMessageBox::AcceptRole));
    REQUIRE(list->currentItem());
    REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == list->currentItem()->text());
    manager.reject();
    REQUIRE(StringFromFile(application->ConfigPath + "routes.json") == before);
}

TEST_CASE("Pasting a Hy2 QR image appends the link without saving a connection")
{
    if (QGuiApplication::platformName() != "offscreen")
        SKIP("Use the isolated offscreen clipboard");
    Fixture fixture;
    ImportConfigWindow dialog;
    const QImage image(QFINDTESTDATA("hy2.png"));
    REQUIRE_FALSE(image.isNull());
    auto input = Child<QPlainTextEdit>(dialog, "vmessConnectionStringTxt");
    input->setPlainText("hy2://existing.example");
    QGuiApplication::clipboard()->setImage(image);
    Child<QPushButton>(dialog, "pasteQrBtn")->click();
    QGuiApplication::clipboard()->clear();
    REQUIRE(input->toPlainText() == "hy2://existing.example\nhy2://fixture@server.example:443?peer=server.example&mport=30000-40000&upmbps=50&downmbps=100");
    REQUIRE(ConnectionManager->GetConnections(DefaultGroupId).isEmpty());
}

TEST_CASE("Cancel after parsing mixed share links leaves the profile untouched")
{
    Fixture fixture;
    ImportConfigWindow dialog;
    auto input = Child<QPlainTextEdit>(dialog, "vmessConnectionStringTxt");
    const QString text =
        "hy2://test@server.example:443/#Valid\nhy2://server.example:65536\nhttp://proxy.example\nhttp://proxy.example:443?security=tls";
    auto button = Child<QPushButton>(dialog, "beginImportBtn");
    REQUIRE_FALSE(button->isEnabled());
    input->setPlainText(QString("hy2://test@server.example:443/#Repeated\n").repeated(1500));
    auto *list = Child<QListWidget>(dialog, "errorsList");
    REQUIRE(QTest::qWaitFor([list] { return list->count() > 0; }));
    input->setPlainText(text);
    REQUIRE_FALSE(button->isEnabled());
    REQUIRE(QTest::qWaitFor([button] { return button->isEnabled(); }));
    REQUIRE(button->text() == "Import 1");
    REQUIRE(list->count() == 4);
    bool reviewed = false;
    QTimer::singleShot(0, &dialog, [&] {
        QTimer::singleShot(0, &dialog, [&] {
            if (auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            {
                reviewed = true;
                box->reject();
            }
        });
        dialog.findChild<QPushButton *>("beginImportBtn")->click();
        dialog.reject();
    });
    REQUIRE(dialog.PerformImportConnection() == 0);
    REQUIRE(reviewed);
    REQUIRE(input->toPlainText() == text);
    REQUIRE(ConnectionManager->GetConnections().isEmpty());
}

TEST_CASE("Batch writes keep identical roots distinct and roll back failed edits")
{
    Fixture fixture;
    const auto root = ComplexRoot();
    int changes = 0;
    QObject::connect(ConnectionManager, &QvConfigHandler::MembershipChanged, ConnectionManager, [&] { ++changes; });
    const auto pairs = ConnectionManager->CreateConnections({ { root, "one", DefaultGroupId, {} }, { root, "two", DefaultGroupId, {} } });
    REQUIRE(pairs.size() == 2);
    REQUIRE(changes == 1);
    QList<ConnectionId> ids{ pairs[0].connectionId, pairs[1].connectionId };
    REQUIRE(GetDisplayName(ids[0]) == "one");
    REQUIRE(GetDisplayName(ids[1]) == "two");
    const auto group = ConnectionManager->CreateGroup("target", false);
    REQUIRE(ConnectionManager->TransferConnections(ids, DefaultGroupId, group, false));
    REQUIRE(ConnectionManager->TransferConnections(ids, DefaultGroupId, group, true));
    REQUIRE(ConnectionManager->GetConnections(DefaultGroupId).isEmpty());
    REQUIRE(ConnectionManager->GetConnections(group) == ids);

    const auto path = application->ConfigPath + "groups.json";
    REQUIRE(QFile::rename(path, path + ".saved"));
    REQUIRE(QDir().mkdir(path));
    REQUIRE(ConnectionManager->CreateConnections({ { root, "copy", group, {} }, { root, "extra", NullGroupId, "new" } }).isEmpty());
    auto edited = root;
    edited["futureRoot"] = false;
    REQUIRE_FALSE(ConnectionManager->UpdateConnection(ids[0], edited, "changed"));
    REQUIRE(GetDisplayName(ids[0]) == "one");
    REQUIRE(ConnectionManager->GetConnectionRoot(ids[0]) == root);
    REQUIRE(ConnectionManager->GetConnections(group) == ids);
    REQUIRE(ConnectionManager->AllGroups().size() == 2);
    const QList<ConnectionGroupPair> removal{ { ids[0], group }, { ids[1], group }, { ids[0], group } };
    REQUIRE_FALSE(ConnectionManager->RemoveMemberships(removal, group));
    REQUIRE(ConnectionManager->GetConnections(group) == ids);
    REQUIRE(ConnectionManager->GetConnectionRoot(ids[0]) == root);
    REQUIRE(QDir().rmdir(path));
    REQUIRE(QFile::rename(path + ".saved", path));
    const int before = changes;
    REQUIRE(ConnectionManager->RemoveMemberships(removal, group));
    REQUIRE(changes == before + 1);
    REQUIRE_FALSE(ConnectionManager->IsValidId(group));
    REQUIRE(ConnectionManager->GetConnections().isEmpty());
}

TEST_CASE("Subscription refresh does not reset pending group DNS settings")
{
    Fixture fixture;
    const auto group = ConnectionManager->CreateGroup("subscription", true);
    GroupManager manager;
    auto list = Child<QListWidget>(manager, "groupList");
    list->setCurrentItem(list->findItems("subscription", Qt::MatchExactly).first());
    EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "pending");
    EditLine(Child<QLineEdit>(manager, "subAddrTxt"), "http://127.0.0.1:1/fixture");
    REQUIRE(ConnectionManager->GetGroupMetaObject(group).subscriptionOption.address.isEmpty());
    Child<QPushButton>(manager, "updateButton")->click();
    REQUIRE_FALSE(Child<QPushButton>(manager, "updateButton")->isEnabled());
    ConnectionManager->SubscriptionFinished(group, true);
    REQUIRE(Child<QLineEdit>(manager, "dnsTagTxt")->text() == "pending");
}

TEST_CASE("Group DNS saves the route reference immediately and preserves array hosts in the editor")
{
    Fixture fixture;
    REQUIRE(ConnectionManager->SaveConnectionConfig());
    {
        GroupManager manager;
        Child<QGroupBox>(manager, "dnsSettingsGB")->setChecked(true);
        EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "new-dns");
        REQUIRE(QMetaObject::invokeMethod(&manager, "on_buttonBox_accepted", Qt::DirectConnection));
        REQUIRE(manager.result() == QDialog::Accepted);
    }
    const auto route = ConnectionManager->GetGroupRoutingId(DefaultGroupId).toString();
    REQUIRE_FALSE(route.isEmpty());
    const auto groups = JsonFromString(StringFromFile(application->ConfigPath + "groups.json"));
    REQUIRE(groups[DefaultGroupId.toString()].toObject()["routeConfigId"].toString() == route);
    const auto path = application->ConfigPath + "routes.json";
    auto routes = JsonFromString(StringFromFile(path));
    auto entry = routes.value(route).toObject();
    auto dns = entry.value("dnsConfig").toObject();
    REQUIRE(dns.value("tag") == "new-dns");
    const QJsonArray ips{ "1.1.1.1", "8.8.8.8" };
    dns["hosts"] = QJsonObject{ { "array.example", ips } };
    entry["dnsConfig"] = dns;
    routes[route] = entry;
    REQUIRE(StringToFile(JsonToString(routes), path));
    delete RouteManager;
    RouteManager = new RouteHandler;
    GroupManager editor;
    EditLine(Child<QLineEdit>(editor, "dnsTagTxt"), "edited");
    REQUIRE(QMetaObject::invokeMethod(&editor, "on_buttonBox_accepted", Qt::DirectConnection));
    REQUIRE(editor.result() == QDialog::Accepted);
    const auto saved = JsonFromString(StringFromFile(path)).value(route).toObject().value("dnsConfig").toObject();
    REQUIRE(saved.value("tag") == "edited");
    REQUIRE(saved.value("hosts").toObject().value("array.example") == ips);
}

TEST_CASE("Repeated and reordered subscriptions keep same-name nodes attached to their endpoints")
{
    Fixture fixture;
    QTcpServer server;
    REQUIRE(server.listen(QHostAddress::LocalHost));
    QByteArray response;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, &response] {
            if (!socket->peek(8192).contains("\r\n\r\n"))
                return;
            socket->readAll();
            socket->write("HTTP/1.1 200 OK\r\nSubscription-Userinfo: upload=7; download=9; total=100; expire=1999999999; token=secret\r\nContent-Length: " + QByteArray::number(response.size()) + "\r\nConnection: close\r\n\r\n" + response);
            socket->disconnectFromHost();
        });
    });
    const auto group = ConnectionManager->CreateGroup("repeat", true);
    auto draft = ConnectionManager->GetGroupMetaObject(group);
    draft.subscriptionOption.address = QString("http://127.0.0.1:%1/sub").arg(server.serverPort());
    draft.subscriptionOption.type = "simple_base64";
    REQUIRE(ConnectionManager->SaveGroupDetails(group, draft));
    const QByteArray a = "hy2://pass@a.example:443#Same";
    const bool sameEndpoint = GENERATE(false, true);
    const QByteArray b = sameEndpoint ? "hy2://other@a.example:443#Same" : "hy2://pass@b.example:443#Same";
    QHash<ConnectionId, QString> expected;
    for (const auto &body :
         { a + "\n" + b, a + "\n" + b, a + "\nhttps://subscription.example/list", b + "\n" + a, b + "\nhy2://pass@a.example:443#Renamed" })
    {
        response = body;
        QEventLoop loop;
        bool success = false;
        QObject::connect(ConnectionManager, &QvConfigHandler::SubscriptionFinished, &loop, [&](const GroupId &, bool ok) {
            success = ok;
            loop.quit();
        });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        ConnectionManager->UpdateSubscriptionAsync(group);
        loop.exec();
        REQUIRE(success);
        const auto updated = ConnectionManager->GetGroupMetaObject(group);
        CHECK(updated.lastSubscriptionSuccess > 0);
        CHECK(updated.subscriptionUsage.size() == 4);
        CHECK(updated.subscriptionUsage.value("download").toInteger() == 9);
        CHECK_FALSE(updated.subscriptionUsage.contains("token"));
        const auto ids = ConnectionManager->GetConnections(group);
        REQUIRE(ids.size() == 2);
        for (const auto &id : ids)
        {
            const auto identity = ConvertConfigToString({ id, group }).section('#', 0, 0);
            REQUIRE(identity.startsWith("hysteria2://"));
            if (expected.size() < 2)
                expected.insert(id, identity);
            REQUIRE(expected.value(id) == identity);
        }
    }
    draft.subscriptionOption.address += "/other";
    REQUIRE(ConnectionManager->SaveGroupDetails(group, draft));
    const auto changed = ConnectionManager->GetGroupMetaObject(group);
    CHECK(changed.subscriptionUsage.isEmpty());
    CHECK(changed.lastSubscriptionSuccess == 0);
}

TEST_CASE("Linked connections update every indexed row and disconnect when the view closes")
{
    Fixture fixture;
    const auto group = ConnectionManager->CreateGroup("linked", false);
    const auto pair = ConnectionManager->CreateConnection(ComplexRoot(), "node", DefaultGroupId);
    REQUIRE(ConnectionManager->TransferConnections({ pair.connectionId }, DefaultGroupId, group, false));
    {
        QTreeView tree;
        ConnectionListHelper helper(&tree);
        ConnectionManager->OnConnectionRenamed(pair.connectionId, "node", "next");
        for (const auto &id : { DefaultGroupId, group })
            REQUIRE(helper.GetConnectionPairIndex({ pair.connectionId, id }).data(ROLE_DISPLAYNAME) == "next");
    }
    // Exercise the first request after the view closes. With no active inbound
    // RealPing reports an error locally without contacting a remote endpoint.
    QSignalSpy finished(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished);
    ConnectionManager->StartLatencyTest(pair.connectionId, REALPING);
    REQUIRE(QTest::qWaitFor([&] { return !finished.isEmpty(); }, 3000));
    CHECK_FALSE(finished.first().at(2).toString().isEmpty());
    const ConnectionGroupPair linked{ pair.connectionId, group };
    REQUIRE(ConnectionManager->RemoveMemberships({ linked, linked }));
    REQUIRE(ConnectionManager->IsValidId(pair));
    REQUIRE_FALSE(ConnectionManager->IsValidId(linked));
    REQUIRE_FALSE(ConnectionManager->RemoveMemberships({ pair, linked }));
    REQUIRE(ConnectionManager->IsValidId(pair));
}

TEST_CASE("Filtered groups and connections cannot be modified through hidden selections")
{
    Fixture fixture;
    REQUIRE_FALSE(ConnectionManager->CreateConnection(ComplexRoot(), "example", DefaultGroupId).isEmpty());
    GroupManager manager;
    const auto table = Child<QTableWidget>(manager, "connectionsTable");
    table->selectRow(0);
    auto remove = Child<QPushButton>(manager, "deleteSelectedConnBtn");
    REQUIRE(remove->isEnabled());
    Child<QLineEdit>(manager, "connectionSearch")->setText("no-results");
    REQUIRE_FALSE(remove->isEnabled());
    auto search = Child<QLineEdit>(manager, "groupSearch");
    search->setText("no-results");
    REQUIRE_FALSE(Child<QLineEdit>(manager, "groupNameTxt")->isEnabled());
    search->clear();
    REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->isEnabled());
}
