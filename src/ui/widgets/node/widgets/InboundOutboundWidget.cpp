#include "InboundOutboundWidget.hpp"

#include "base/Qv2rayBase.hpp"
#include "core/CoreUtils.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/editors/w_InboundEditor.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "ui/widgets/editors/w_OutboundEditor.hpp"

InboundOutboundWidget::InboundOutboundWidget(ComplexTagNodeMode mode, std::shared_ptr<NodeDispatcher> _d, QWidget *parent) : QvNodeWidget(_d, parent)
{
    workingMode = mode;
    setupUi(this);
    editBtn->setToolTip(tr("Edit settings"));
    editJsonBtn->setToolTip(tr("Edit JSON"));
    editBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("edit")));
    editJsonBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("code")));
}

void InboundOutboundWidget::setValue(std::shared_ptr<INBOUND> data)
{
    assert(workingMode == NODE_INBOUND);
    inboundObject = data;
    tagTxt->setText(getTag(*data));
}

void InboundOutboundWidget::setValue(std::shared_ptr<OutboundObjectMeta> data)
{
    assert(workingMode == NODE_OUTBOUND);
    outboundObject = data;
    tagTxt->setText(outboundObject->getDisplayName());
    isExternalOutbound = outboundObject->metaType == METAOUTBOUND_EXTERNAL;
    statusLabel->setText(isExternalOutbound ? tr("Linked") : "");
    tagTxt->setEnabled(!isExternalOutbound);
}

void InboundOutboundWidget::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange:
        {
            retranslateUi(this);
            break;
        }
        default: break;
    }
}

void InboundOutboundWidget::on_editBtn_clicked()
{
    edit(false);
}

void InboundOutboundWidget::on_editJsonBtn_clicked()
{
    edit(true);
}

void InboundOutboundWidget::edit(bool json)
{
    const bool inbound = workingMode == NODE_INBOUND;
    const auto externalId = isExternalOutbound ? outboundObject->connectionId : NullConnectionId;
    CONFIGROOT root;
    QJsonObject original;
    if (isExternalOutbound)
    {
        if (QvMessageBoxAsk(parentWidget(), tr("Linked connection"), tr("Edit the original saved connection?")) != Yes)
            return;
        root = ConnectionManager->GetConnectionRoot(externalId);
        original = root.value("outbounds").toArray().at(0).toObject();
        if (original.isEmpty())
            return;
    }
    else
        original = inbound ? inboundObject->raw() : outboundObject->realOutbound.raw();

    QJsonObject edited;
    if (json)
        edited = JsonEditor(original, parentWidget()).OpenEditor();
    else if (inbound)
        edited = InboundEditor(INBOUND(original), parentWidget()).OpenEditor();
    else
        edited = OutboundEditor(OUTBOUND(original), parentWidget()).OpenEditor(true);
    if (original == edited)
        return;

    if (!inbound && edited.value("protocol").toString().trimmed().isEmpty())
    {
        QvMessageBoxWarn(parentWidget(), tr("Edit Outbound"), tr("Specify an outbound protocol. The previous settings were kept."));
        return;
    }
    if (isExternalOutbound)
    {
        root = Qv2ray::core::connection::ReplaceEditedSingleOutbound(root, OUTBOUND(edited));
        while (!ConnectionManager->UpdateConnection(externalId, root))
            if (QvMessageBoxAsk(parentWidget(), tr("Edit Outbound"), tr("Could not save the external connection. Retry?")) != Yes)
                return;
        return;
    }

    const auto tag = edited.value("tag").toString();
    if (!renameTag(tag))
    {
        QvMessageBoxWarn(parentWidget(), tr("Routing tag"), tr("The tag is empty or already in use. The previous tag was kept."));
        edited["tag"] = original.value("tag");
    }
    if (inbound)
        *inboundObject = INBOUND(edited);
    else
        outboundObject->realOutbound = OUTBOUND(edited);
    tagTxt->setText(edited.value("tag").toString());
    BLACK(tagTxt);
}

bool InboundOutboundWidget::renameTag(const QString &tag)
{
    const bool inbound = workingMode == NODE_INBOUND;
    const auto old = inbound ? getTag(*inboundObject) : outboundObject->getDisplayName();
    return old == tag || (inbound ? dispatcher->RenameTag<NODE_INBOUND>(old, tag) : dispatcher->RenameTag<NODE_OUTBOUND>(old, tag));
}

void InboundOutboundWidget::on_tagTxt_textEdited(const QString &tag)
{
    if (!renameTag(tag))
    {
        RED(tagTxt);
        return;
    }
    BLACK(tagTxt);
    if (workingMode == NODE_INBOUND)
        (*inboundObject)["tag"] = tag;
    else
        outboundObject->realOutbound["tag"] = tag;
}
