#pragma once
#include "QvAutoCompleteTextEdit.hpp"
#include "base/Qv2rayBase.hpp"
#include "ui_RouteSettingsMatrix.h"

#include <optional>

class RouteSettingsMatrixWidget
    : public QWidget
    , private Ui::RouteSettingsMatrix
{
    Q_OBJECT

  public:
    RouteSettingsMatrixWidget(const QString &assetsDirPath, QWidget *parent = nullptr);
    void SetRouteConfig(const QvConfig_Route &conf);
    QvConfig_Route GetRouteConfig() const;

  private:
    struct RuleGroup
    {
        QToolButton *toggle;
        Qv2ray::ui::widgets::AutoCompleteTextEdit *domains;
        Qv2ray::ui::widgets::AutoCompleteTextEdit *ips;
    };
    RuleGroup AddRuleGroup(const QString &key, const QString &action, const QString &description, const QStringList &geoDomains, const QStringList &geoIPs);

    std::optional<QString> openFileDialog();
    std::optional<QString> saveFileDialog();

    RuleGroup blockRules;
    RuleGroup proxyRules;
    RuleGroup directRules;
    QString domainMatcher;
  private slots:
    void on_importSchemeBtn_clicked();
    void on_exportSchemeBtn_clicked();

};
