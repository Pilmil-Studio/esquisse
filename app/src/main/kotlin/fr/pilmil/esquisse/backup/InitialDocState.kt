package fr.pilmil.esquisse.backup

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

/**
 * `state.bin` d'un document vierge (format v2 du moteur, `engine/src/doc/doc_state.cpp`) : toile [width] x [height],
 * `seq = 0`, un seul calque (id 1) et aucune tuile.
 *
 * Le moteur ne rejoue le journal à l'ouverture que si `state.bin` existe (il lit alors les enregistrements de
 * `seq > state.seq`). Poser ce fichier devant un `journal.bin` reçu d'une archive fait donc reconstruire le dessin
 * par rejeu au premier `es_doc_open`. Doit rester identique à l'état initial créé par `Engine::openDocument`.
 */
object InitialDocState {
    private const val STATE_VERSION: Byte = 2
    private const val PACK_NAME = "tiles.pack"

    fun bytes(width: Int, height: Int): ByteArray {
        val pack = PACK_NAME.toByteArray(Charsets.US_ASCII)
        val buf = ByteBuffer.allocate(128).order(ByteOrder.LITTLE_ENDIAN)
        buf.put(STATE_VERSION)
        buf.putInt(width)
        buf.putInt(height)
        buf.putLong(0L) // seq
        buf.putInt(pack.size)
        buf.put(pack)
        buf.putInt(1) // nombre de calques
        buf.putInt(1) // id
        buf.putInt(0) // ordre
        buf.putFloat(1f) // opacité
        buf.putInt(0) // mode de fusion : normal
        buf.put(1.toByte()) // drapeaux : visible, ni verrou alpha ni détourage
        buf.putInt(0) // longueur du nom
        buf.putInt(0) // nombre de tuiles
        buf.putInt(0) // nombre d'entrées d'historique
        val payloadLen = buf.position()
        val crc = CRC32().apply { update(buf.array(), 0, payloadLen) }.value
        buf.putInt(crc.toInt())
        return buf.array().copyOf(buf.position())
    }
}
