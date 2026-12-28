package fr.pilmil.esquisse.atelier

import androidx.annotation.StringRes
import fr.pilmil.esquisse.R

/** Message d'un `ES_ERR_UNSUPPORTED` : un calque vectoriel n'accepte aucune opération sur ses pixels. */
@StringRes
fun unsupportedMessage(vectorActive: Boolean, maskTarget: Boolean): Int =
    if (vectorActive && !maskTarget) R.string.ux_vector_err_pixels else R.string.msg_not_available
