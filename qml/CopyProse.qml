import QtQuick

// A paragraph that can be selected and copied, with more room between its lines than CopyText, which only marked up
// text can have. What it says is still shown as is.
CopyText {
    required property string plain
    property real lineHeight: 1.25

    textFormat: TextEdit.RichText
    text: "<p style=\"margin:0; white-space:pre-wrap; line-height:" + Math.round(lineHeight * 100) + "%\">"
        + plain.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/\n/g, "<br>") + "</p>"
    Accessible.name: plain
}
