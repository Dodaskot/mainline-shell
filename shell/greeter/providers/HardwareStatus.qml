// SPDX-License-Identifier: MIT
import QtQuick
import "backend" as Backend

Item {
    readonly property var snapshot: state.snapshot
    Backend.StatusProvider { id: state }
}
