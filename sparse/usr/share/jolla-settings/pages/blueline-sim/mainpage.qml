import QtQuick 2.6
import Sailfish.Silica 1.0
import Nemo.DBus 2.0

Page {
    id: page

    readonly property bool chinese: Qt.locale().name.indexOf("zh") === 0
    readonly property string physicalSim: chinese ? "实体 SIM" : "Physical SIM"
    property string activeSlot: ""
    property bool ready: false
    property bool switching: false
    property string failure: ""

    function refresh() {
        sim.typedCall("GetActive", [], function(slot) {
            activeSlot = slot
            ready = true
        }, function() {
            ready = false
            failure = chinese ? "无法读取 SIM 卡状态" : "Could not read SIM status"
        })
    }

    function select(slot) {
        switching = true
        failure = ""
        sim.typedCall("Select", [{ "type": "s", "value": slot }], function(active) {
            activeSlot = active
            switching = false
        }, function() {
            switching = false
            failure = chinese ? "无法切换到选中的 SIM 卡" : "Could not switch to the selected SIM"
            refresh()
        })
    }

    onStatusChanged: {
        if (status === PageStatus.Active && !switching) {
            refresh()
        }
    }

    DBusInterface {
        id: sim
        bus: DBus.SystemBus
        service: "io.github.sailfish_on_blueline.Sim"
        path: "/io/github/sailfish_on_blueline/Sim"
        iface: "io.github.sailfish_on_blueline.Sim"
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: content.height

        Column {
            id: content
            width: parent.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: page.chinese ? "SIM 卡" : "SIM cards"
            }

            DetailItem {
                label: page.chinese ? "当前 SIM 卡" : "Active SIM"
                value: {
                    if (page.activeSlot === "physical") {
                        return page.physicalSim
                    }
                    if (page.activeSlot === "esim") {
                        return "eSIM"
                    }
                    return page.chinese ? "未知" : "Unknown"
                }
            }

            ButtonLayout {
                Button {
                    text: page.physicalSim
                    enabled: page.ready && !page.switching && page.activeSlot !== "physical"
                    onClicked: page.select("physical")
                }

                Button {
                    text: "eSIM"
                    enabled: page.ready && !page.switching && page.activeSlot !== "esim"
                    onClicked: page.select("esim")
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                visible: page.switching || page.failure.length > 0
                text: page.switching
                      ? (page.chinese ? "正在切换 SIM 卡…" : "Switching SIM…")
                      : page.failure
                color: Theme.secondaryHighlightColor
            }
        }
    }
}
