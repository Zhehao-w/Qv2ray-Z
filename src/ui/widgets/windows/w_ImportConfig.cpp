#include "w_ImportConfig.hpp"

#include "3rdparty/quirc/lib/quirc.h"
#include "base/Hysteria2Config.hpp"

#include <QClipboard>
#include <QMessageBox>
#include <cstring>
#include <memory>

#include "core/connection/Serialization.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "utils/QvHelpers.hpp"

#include <QFileDialog>
#include <QTextBlock>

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
    setWindowTitle(tr("Import Connections"));
    connect(pasteQrBtn, &QPushButton::clicked, this, [this] {
        const auto links = ReadQrLinks(QGuiApplication::clipboard()->image());
        errorsList->clear();
        if (links.isEmpty())
            errorsList->addItem(tr("Copy an image containing a share link QR code first."));
        else
            vmessConnectionStringTxt->appendPlainText(links.join('\n'));
    });
    connect(vmessConnectionStringTxt, &QPlainTextEdit::textChanged, errorsList, &QListWidget::clear);
    //
    auto defaultItemIndex = 0;
    for (const auto &gid : ConnectionManager->AllGroups())
    {
        groupCombo->addItem(GetDisplayName(gid), gid.toString());
        if (gid == DefaultGroupId)
            defaultItemIndex = groupCombo->count() - 1;
    }
    groupCombo->setCurrentIndex(defaultItemIndex);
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

void ImportConfigWindow::on_beginImportBtn_clicked()
{
    connectionsToExistingGroup.clear();
    connectionsToNewGroup.clear();
    QString aliasPrefix = nameTxt->text();

    switch (tabWidget->currentIndex())
    {
        case LINK_PAGE:
        {
            errorsList->clear();
            int valid = 0, invalid = 0, line = 0;
            const auto lines = vmessConnectionStringTxt->toPlainText().split('\n');
            for (const auto &text : lines)
            {
                ++line;
                const auto link = text.trimmed();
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
                for (const auto &[name, root] : entries)
                {
                    ++valid;
                    auto &dest = group.isEmpty() ? connectionsToExistingGroup[GroupId{ groupCombo->currentData().toString() }]
                                                 : connectionsToNewGroup[group];
                    dest.insert(name, root);
                    auto item = new QListWidgetItem(tr("%1 · %2").arg(name, GetConnectionInfo(root).protocol), errorsList);
                    item->setData(Qt::UserRole, line);
                }
            }
            if (!valid)
            {
                if (!invalid)
                    errorsList->addItem(tr("Paste a share link to continue."));
                return;
            }
            if (invalid || valid > 1)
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
            // From File...
            bool ImportAsComplex = keepImportedInboundCheckBox->isChecked();
            const auto path = fileLineTxt->text();

            if (const auto &result = V2RayKernelInstance::ValidateConfig(path); result)
            {
                QvMessageBoxWarn(this, tr("Import config file"), *result);
                return;
            }

            aliasPrefix += "_" + QFileInfo(path).fileName();
            CONFIGROOT config = ConvertConfigFromFile(path, ImportAsComplex);
            connectionsToExistingGroup[GroupId{ groupCombo->currentData().toString() }].insert(aliasPrefix, config);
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
    connectionsToExistingGroup.clear();
    JsonEditor w(QJsonObject(), this);
    const auto result = w.OpenEditor();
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
