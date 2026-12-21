package fr.pilmil.esquisse.ui

internal enum class ActivePopover {
    NONE,
    BRUSHES,
    ERASER,
    COLOR,
    ATELIER,
    SETTINGS,
    TOOLS,
}

internal data class ToolSelection(val eraser: Boolean, val popover: ActivePopover) {
    fun tap(useEraser: Boolean): ToolSelection {
        val options = if (useEraser) ActivePopover.ERASER else ActivePopover.BRUSHES
        val showOptions = eraser == useEraser && popover != options
        return ToolSelection(useEraser, if (showOptions) options else ActivePopover.NONE)
    }
}
