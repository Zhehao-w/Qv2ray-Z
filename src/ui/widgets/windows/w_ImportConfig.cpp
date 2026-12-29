#include "w_ImportConfig.hpp"

#include "3rdparty/quirc/lib/quirc.h"
#include "base/Hysteria2Config.hpp"
#include "base/models/QvComplexConfigModels.hpp"

#include <QClipboard>
#include <QMessageBox>
#include <algorithm>
#include <cstring>
#include <memory>

#include "core/connection/Serialization.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "utils/QvHelpers.hpp"

#include <QElapsedTimer>
#include <QFileDialog>
#include <QTextBlock>
#include <QTimer>

namespace
{
    constexpr auto LINK_PAGE = 0;
    constexpr auto ADVANCED_PAGE = 1;

    QStringList ReadQrLinks(QImage image)
    {
        if (image.isNull())
            return {};
        if (image.width() > 2048 || image.height() > 2048)
            image = image.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        image = image.convertToFormat(QImage::Format_Grayscale8);
        std::unique_ptr<quirc, decltype(&quirc_destroy)> reader(quirc_new(), quirc_destroy);
        if (image.isNull() || !reader || quirc_resize(reader.get(), image.width(), image.height()) < 0)
            return {};
        auto pixels = quirc_begin(reader.get(), nullptr, nullptr);
        for (int y = 0; y < image.height(); ++y)
            std::memcpy(pixels + y * image.width(), image.constScanLine(y), image.width());
        quirc_end(reader.get());

        QStringList links;
        for (int i = 0; i < quirc_count(reader.get()); ++i)
        {
            quirc_code code{};
            quirc_data data{};
            quirc_extract(reader.get(), i, &code);
            if (quirc_decode(&code, &data) != QUIRC_SUCCESS)
                continue;
            const auto link = QString::fromUtf8(reinterpret_cast<const char *>(data.payload), data.payload_len).trimmed();
            if (link.contains("://") && !link.contains('\n') && !link.contains('\r') && !link.contains(QChar::Null))
                links.append(link);
        }
        return links;
    }
} // namespace

ImportConfigWindow::ImportConfigWindow(QWidget *parent) : QvDialog(parent)
{
    setupUi(this);
    vmessConnectionStringTxt->setFocus();
    vmessConnectionStringTxt->setTabChangesFocus(true);
    setWindowTitle(tr("Import Connections"));
    connect(pasteQrBtn, &QPushButton::clicked, this, [this] {
        const auto links = ReadQrLinks(QGuiApplication::clipboard()->image());
        errorsList->clear();
        if (links.isEmpty())
            errorsList->addItem(tr("Copy an image containing a share link QR code first."));
        else
            vmessConnectionStringTxt->appendPlainText(links.join('\n'));
    });
    previewTimer = new QTimer(this);
    previewTimer->setSingleShot(true);
    connect(previewTimer, &QTimer::timeout, this, &ImportConfigWindow::previewBatch);
    auto timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(180);
    const auto schedule = [this, timer] {
        previewTimer->stop();
        valid = invalid = 0;
        errorsList->clear();
        beginImportBtn->setEnabled(false);
        timer->start();
    };
    connect(timer, &QTimer::timeout, this, &ImportConfigWindow::refreshPreview);
    connect(vmessConnectionStringTxt, &QPlainTextEdit::textChanged, this, schedule);
    connect(nameTxt, &QLineEdit::textChanged, this, schedule);
    connect(groupCombo, &QComboBox::currentIndexChanged, this, schedule);
    connect(tabWidget, &QTabWidget::currentChanged, this, [this, timer] { timer->stop(); refreshPreview(); });
    connect(fileLineTxt, &QLineEdit::textChanged, this, &ImportConfigWindow::refreshPreview);
    errorsList->setWordWrap(true);
    errorsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    errorsList->setResizeMode(QListView::Adjust);
    //
    auto defaultItemIndex = 0;
    for (const auto &gid : ConnectionManager->AllGroups())
    {
        groupCombo->addItem(GetDisplayName(gid), gid.toString());
        if (gid == DefaultGroupId)
            defaultItemIndex = groupCombo->count() - 1;
    }
    groupCombo->setCurrentIndex(defaultItemIndex);
    timer->stop();
    refreshPreview();
}

QMultiMap<QString, CONFIGROOT> ImportConfigWindow::SelectConnection(bool outboundsOnly)
{
    importing = false;
    keepImportedInboundCheckBox->setEnabled(!outboundsOnly);
    groupCombo->setEnabled(false);
    if (exec() != Accepted)
        return {};
    QMultiMap<QString, CONFIGROOT> conn;
    for (const auto &connEntry : connectionsToNewGroup.values())
    {
        conn += connEntry;
    }
    for (const auto &connEntry : connectionsToExistingGroup.values())
    {
        conn += connEntry;
    }
    return conn;
}

int ImportConfigWindow::PerformImportConnection()
{
    importing = true;
    return exec() == Accepted ? imported : 0;
}

void ImportConfigWindow::accept()
{
    if (importing)
    {
        QList<QvConfigHandler::NewConnection> batch;
        const auto append = [&](const auto &entries, const GroupId &group, const QString &newGroup) {
            for (const auto &[alias, root] : entries.asKeyValueRange())
            {
                auto name = alias;
                if (name.isEmpty())
                {
                    const auto [protocol, host, port] = GetConnectionInfo(root);
                    name = protocol + "/" + host + ":" + QString::number(port) + "-" + GenerateRandomString(5);
                }
                batch.append({ root, name, group, newGroup });
            }
        };
        for (const auto &[name, entries] : connectionsToNewGroup.asKeyValueRange())
            append(entries, NullGroupId, name);
        for (const auto &[group, entries] : connectionsToExistingGroup.asKeyValueRange())
            append(entries, group, {});
        imported = ConnectionManager->CreateConnections(batch).size();
        if (!imported)
        {
            QvMessageBoxWarn(this, tr("Import Connections"), tr("Nothing was imported. Check the configuration and directory permissions."));
            return;
        }
    }
    QDialog::accept();
}

void ImportConfigWindow::refreshPreview()
{
    previewTimer->stop();
    connectionsToExistingGroup.clear();
    connectionsToNewGroup.clear();
    if (tabWidget->currentIndex() != LINK_PAGE)
    {
        beginImportBtn->setEnabled(!fileLineTxt->text().trimmed().isEmpty());
        beginImportBtn->setText(tr("Import"));
        return;
    }
    errorsList->clear();
    beginImportBtn->setEnabled(false);
    line = valid = invalid = duplicates = 0;
    seenLinks.clear();
    previewLines = vmessConnectionStringTxt->toPlainText().split('\n');
    previewBatch();
}

void ImportConfigWindow::previewBatch()
{
    // Parsers can call plugins. Keep them on the UI thread and yield between batches.
    QElapsedTimer budget;
    budget.start();
    const auto aliasPrefix = nameTxt->text();
    while (line < previewLines.size())
    {
        if (budget.elapsed() >= 6)
        {
            label_7->setText(tr("Checking links… %1 / %2").arg(line).arg(previewLines.size()));
            previewTimer->start(1);
            return;
        }
        const auto link = previewLines.at(line++).trimmed();
        if (link.isEmpty() || link.startsWith("#") || link.startsWith("//"))
            continue;
        auto alias = aliasPrefix;
        QString error, group;
        const auto entries = ConvertConfigFromString(link, &alias, &error, &group);
        if (entries.isEmpty() || !error.isEmpty())
        {
            ++invalid;
            const auto reason = Qv2ray::base::hysteria2::IsShareLink(link) && !error.isEmpty() ? error :
                                link.startsWith("https://") ? tr("Use Groups for subscriptions") : tr("Invalid or unsupported link");
            auto item = new QListWidgetItem(tr("Line %1 · %2").arg(line).arg(reason), errorsList);
            item->setData(Qt::UserRole, line);
            continue;
        }
        if (seenLinks.contains(link))
            ++duplicates;
        seenLinks.insert(link);
        for (const auto &[name, root] : entries)
        {
            ++valid;
            auto &dest = group.isEmpty() ? connectionsToExistingGroup[GroupId{ groupCombo->currentData().toString() }]
                                         : connectionsToNewGroup[group];
            dest.insert(name, root);
            const auto info = GetConnectionInfo(root);
            const auto protocol = ProtocolDisplayName(info.protocol);
            auto item = new QListWidgetItem(tr("%1 · %2").arg(name.isEmpty() ? info.address : name, protocol), errorsList);
            item->setData(Qt::UserRole, line);
        }
    }
    previewLines.clear();
    seenLinks.clear();
    if (!valid && !invalid)
        errorsList->addItem(tr("Paste links or a QR image to preview connections here."));
    label_7->setText(valid || invalid ? tr("%1 valid · %2 invalid").arg(valid).arg(invalid) : tr("Import preview"));
    if (duplicates)
        label_7->setText(label_7->text() + tr(" · %1 repeated links included").arg(duplicates));
    beginImportBtn->setText(valid ? tr("Import %1").arg(valid) : tr("Import"));
    beginImportBtn->setEnabled(valid > 0);
}

void ImportConfigWindow::on_beginImportBtn_clicked()
{
    QString aliasPrefix = nameTxt->text();
    switch (tabWidget->currentIndex())
    {
        case LINK_PAGE:
        {
            if (!valid || previewTimer->isActive())
                return;
            if (invalid)
            {
                QMessageBox preview(QMessageBox::Question, tr("Review Import"),
                                    tr("%1 valid connections · %2 invalid lines\nOnly valid connections will be imported.").arg(valid).arg(invalid),
                                    QMessageBox::Cancel, this);
                auto proceed = preview.addButton(tr("Import %1").arg(valid), QMessageBox::AcceptRole);
                preview.exec();
                if (preview.clickedButton() != proceed)
                    return;
            }
            break;
        }
        case ADVANCED_PAGE:
        {
            const auto path = fileLineTxt->text();
            const GroupId group{ groupCombo->currentData().toString() };
            const auto config = ConvertConfigFromFile(path, keepImportedInboundCheckBox->isChecked());
            // Xray only understands the expanded profile. Keep the editable links and chains on disk.
            const auto outbounds = config.value("outbounds").toArray();
            const bool needsExpansion = std::any_of(outbounds.begin(), outbounds.end(), [](const auto &entry)
                                                    { return !entry.toObject().value(META_OUTBOUND_KEY_NAME).toObject().isEmpty(); });
            std::optional<QString> error;
            if (needsExpansion)
            {
                const auto runtime = RouteManager->GenerateFinalConfig(config, ConnectionManager->GetGroupRoutingId(group), false);
                if (runtime.isEmpty())
                    error = RouteManager->GetRuntimeConfigError(config).value_or(
                        tr("Check proxy chains and make sure linked connections exist locally."));
                else
                    error = V2RayKernelInstance::PrepareConnection(runtime);
            }
            else
                error = V2RayKernelInstance::ValidateConfig(path);
            if (error)
            {
                QvMessageBoxWarn(this, tr("Import config file"), *error);
                return;
            }

            aliasPrefix += "_" + QFileInfo(path).fileName();
            connectionsToExistingGroup[group].insert(aliasPrefix, config);
            break;
        }
    }

    accept();
}

void ImportConfigWindow::on_errorsList_currentItemChanged(QListWidgetItem *current, QListWidgetItem *previous)
{
    Q_UNUSED(previous)

    if (!current)
        return;

    const int line = current->data(Qt::UserRole).toInt();
    if (line <= 0)
        return;
    QTextCursor c(vmessConnectionStringTxt->document()->findBlockByNumber(line - 1));
    c.select(QTextCursor::BlockUnderCursor);
    vmessConnectionStringTxt->setTextCursor(c);
}

void ImportConfigWindow::on_cancelImportBtn_clicked()
{
    reject();
}

void ImportConfigWindow::on_jsonEditBtn_clicked()
{
    connectionsToNewGroup.clear();
    previewTimer->stop();
    connectionsToExistingGroup.clear();
    JsonEditor w(QJsonObject(), this);
    const auto result = w.OpenEditor(true);
    const auto alias = nameTxt->text();
    const auto isChanged = w.result() == QDialog::Accepted;

    if (isChanged)
    {
        connectionsToExistingGroup[GroupId{ groupCombo->currentData().toString() }].insert(alias, CONFIGROOT(result));
        accept();
    }
}

void ImportConfigWindow::on_selectFileBtn_clicked()
{
    const auto dir = QFileDialog::getOpenFileName(this, tr("Select file to import"));
    fileLineTxt->setText(dir);
}
