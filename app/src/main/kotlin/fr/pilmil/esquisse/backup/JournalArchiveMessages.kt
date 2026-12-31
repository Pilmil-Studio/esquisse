package fr.pilmil.esquisse.backup

import fr.pilmil.esquisse.R

/** Libellé (ressource) à montrer pour une erreur d'archive de journal ; toute autre erreur compte comme une erreur d'E/S. */
fun journalArchiveErrorRes(error: Throwable): Int =
    when ((error as? JournalArchiveException)?.reason) {
        JournalArchiveException.Reason.EMPTY -> R.string.journal_error_empty
        JournalArchiveException.Reason.BASE_NOT_IN_JOURNAL -> R.string.journal_error_base
        JournalArchiveException.Reason.LINKED_LAYERS -> R.string.journal_error_linked
        JournalArchiveException.Reason.MISSING_FONT -> R.string.journal_error_font
        JournalArchiveException.Reason.TOO_LARGE -> R.string.journal_error_too_large
        JournalArchiveException.Reason.UNSUPPORTED_VERSION -> R.string.journal_error_version
        JournalArchiveException.Reason.CORRUPTED -> R.string.journal_error_corrupted
        JournalArchiveException.Reason.CANVAS_UNSUPPORTED -> R.string.journal_error_canvas
        JournalArchiveException.Reason.IO, null -> R.string.journal_error_io
    }
