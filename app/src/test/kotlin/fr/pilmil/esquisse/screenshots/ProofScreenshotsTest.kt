package fr.pilmil.esquisse.screenshots

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import fr.pilmil.esquisse.provenance.AtelierIdentity
import fr.pilmil.esquisse.provenance.Bip39Language
import fr.pilmil.esquisse.provenance.DeviceSealCertificate
import fr.pilmil.esquisse.provenance.KeyTrustStatus
import fr.pilmil.esquisse.provenance.KnownDeviceEntry
import fr.pilmil.esquisse.provenance.OfflineQrCode
import fr.pilmil.esquisse.provenance.ProvenanceKeyBacking
import fr.pilmil.esquisse.provenance.ProvenanceVerdict
import fr.pilmil.esquisse.provenance.QrKeyPayloadCodec
import fr.pilmil.esquisse.provenance.TimestampReceiptInfo
import fr.pilmil.esquisse.provenance.VerificationReport
import fr.pilmil.esquisse.ui.ArtistIdentityContent
import fr.pilmil.esquisse.ui.ArtistRestoreContent
import fr.pilmil.esquisse.ui.EsquisseColors
import fr.pilmil.esquisse.ui.EsquisseStationeryTheme
import fr.pilmil.esquisse.ui.EsquisseStudioTheme
import fr.pilmil.esquisse.ui.VerifyArtworkContent
import org.junit.Rule
import org.junit.Test
import java.util.Locale

private object ProofScreenshotFixtures {
    const val ARTIST_NAME = "Atelier Léa"
    const val MASTER_SHORT_ID = "ESQ-98FB-BC1F-XNKZ"
    const val MASTER_FP = "4a1eb5b02fed67f40bfd74d04f88648a3fdb6ae86335e916a2c2de09511da0ea"
    const val DEVICE_SHORT_ID = "ESQ-2409-A71C-9M2P"
    const val DEVICE_FP = "1209a71c9a2b3c4d5e6f708192a3b4c5d6e7f8091a2b3c4d5e6f708192a3b4c5"

    val sampleWords = listOf(
        "abaisser", "abandon", "abdiquer", "abeille",
        "abolir", "aborder", "aboutir", "aboyer",
        "abrasif", "abreuver", "abriter", "abroger",
    )

    val qrPayload: String = QrKeyPayloadCodec.encode(MASTER_FP, ARTIST_NAME)!!
    val qrMatrix = OfflineQrCode.encodeOrNull(qrPayload)!!

    val sampleIdentity = AtelierIdentity(
        artistName = ARTIST_NAME,
        wordlistLang = Bip39Language.FR,
        masterPublicKeySpkiB64 = "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE",
        masterFingerprintSha256 = MASTER_FP,
        masterShortId = MASTER_SHORT_ID,
        deviceSealCert = DeviceSealCertificate("e30", "sig"),
        knownDevices = listOf(
            KnownDeviceEntry(
                deviceFingerprintSha256 = DEVICE_FP,
                deviceShortId = DEVICE_SHORT_ID,
                devicePublicKeySpkiB64 = "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE",
                deviceBacking = ProvenanceKeyBacking.TEE,
                addedUtc = "2026-12-25T18:00:00Z",
                deviceSealCert = DeviceSealCertificate("e30", "sig"),
            ),
        ),
        revokedDevices = emptyList(),
        createdUtc = "2026-12-25T18:00:00Z",
    )

    val sampleReport = VerificationReport(
        verdict = ProvenanceVerdict.VERIFIED_EXACT,
        trustStatus = KeyTrustStatus.TRUSTED_EXACT,
        artistName = ARTIST_NAME,
        deviceShortId = DEVICE_SHORT_ID,
        deviceFingerprintSha256 = DEVICE_FP,
        masterShortId = MASTER_SHORT_ID,
        masterFingerprintSha256 = MASTER_FP,
        keyBacking = ProvenanceKeyBacking.TEE,
        timestampReceipts = listOf(
            TimestampReceiptInfo(
                kind = "rfc3161",
                valid = true,
                digestHex = MASTER_FP,
                genTimeUtc = "2026-12-25T19:05:12Z",
            ),
        ),
        manifestSummary = mapOf(
            "genesis_mode" to "blank",
            "session_stats" to mapOf(
                "stroke_count" to 148,
                "total_sample_count" to 18420,
                "session_count" to 2,
                "active_draw_duration_ms" to 1_345_000L,
                "input_integrity" to mapOf(
                    "os_verified_event_count" to 148,
                    "accessibility_generated_count" to 0,
                    "obscured_window_count" to 0,
                ),
                "kinematics" to mapOf(
                    "pressure_mean_milli" to 540,
                    "speed_mean_px_s" to 390,
                    "pause_p50_ms" to 580,
                    "cancelled_rate_bps" to 120,
                ),
            ),
            "provenance_disclosures" to mapOf(
                "import_record_seqs" to listOf(14L),
                "selective_undo_count" to 2,
                "fork_layer_count" to 1,
                "text_record_count" to 0,
            ),
        ),
    )

    @Composable
    fun IdentityView(dark: Boolean) {
        val wrapper: @Composable (@Composable () -> Unit) -> Unit = { body ->
            if (dark) {
                EsquisseStudioTheme {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .background(EsquisseColors.StudioInk)
                            .padding(16.dp),
                    ) { body() }
                }
            } else {
                EsquisseStationeryTheme {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .background(EsquisseColors.StationeryBg)
                            .padding(16.dp),
                    ) { body() }
                }
            }
        }
        wrapper {
            ArtistIdentityContent(
                identity = sampleIdentity,
                currentDeviceFingerprint = DEVICE_FP,
                artistNameInput = ARTIST_NAME,
                onArtistNameChange = {},
                onSaveArtistName = {},
                selectedLanguage = Bip39Language.FR,
                onSelectLanguage = {},
                qrPayload = qrPayload,
                qrMatrix = qrMatrix,
                mnemonicWords = sampleWords,
                quizIndices = 2 to 8,
            )
        }
    }

    @Composable
    fun RestoreView() {
        EsquisseStationeryTheme {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(EsquisseColors.StationeryBg)
                    .padding(16.dp),
            ) {
                ArtistRestoreContent(
                    selectedTab = 0,
                    onSelectTab = {},
                    wordsInput = sampleWords.joinToString(" "),
                    onWordsInputChange = {},
                    selectedLanguage = Bip39Language.FR,
                    onSelectLanguage = {},
                    artistName = ARTIST_NAME,
                    onArtistNameChange = {},
                    backupFileName = "atelier-lea.esqkey-backup",
                    backupPassphrase = "",
                    onBackupPassphraseChange = {},
                    decryptedBackupReady = false,
                    errorMessage = null,
                )
            }
        }
    }

    @Composable
    fun VerifyView(dark: Boolean) {
        val wrapper: @Composable (@Composable () -> Unit) -> Unit = { body ->
            if (dark) {
                EsquisseStudioTheme {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .background(EsquisseColors.StudioInk)
                            .padding(16.dp),
                    ) { body() }
                }
            } else {
                EsquisseStationeryTheme {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .background(EsquisseColors.StationeryBg)
                            .padding(16.dp),
                    ) { body() }
                }
            }
        }
        wrapper {
            VerifyArtworkContent(
                mainFileName = "collines_du_soir.png",
                companionFileName = "collines_du_soir.esqproof",
                keyCardFileName = null,
                receiptFileName = null,
                expectedRef = qrPayload,
                onExpectedRefChange = {},
                parsedQrFromInput = QrKeyPayloadCodec.parseOrNull(qrPayload),
                hasReplayableJournal = true,
                report = sampleReport,
            )
        }
    }
}

class ProofScreenshotsTest {

    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr"),
        theme = "android:Theme.Material.Light.NoActionBar",
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    @Test
    fun artistIdentity_stationery_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f))
        paparazzi.snapshot { ProofScreenshotFixtures.IdentityView(dark = false) }
    }

    @Test
    fun artistIdentity_studio_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f))
        paparazzi.snapshot { ProofScreenshotFixtures.IdentityView(dark = true) }
    }

    @Test
    fun artistIdentity_de_2x() {
        Locale.setDefault(Locale.GERMAN)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f))
        paparazzi.snapshot { ProofScreenshotFixtures.IdentityView(dark = false) }
    }

    @Test
    fun artistRestore_stationery_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f))
        paparazzi.snapshot { ProofScreenshotFixtures.RestoreView() }
    }

    @Test
    fun artistRestore_de_2x() {
        Locale.setDefault(Locale.GERMAN)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f))
        paparazzi.snapshot { ProofScreenshotFixtures.RestoreView() }
    }

    @Test
    fun verifyArtwork_stationery_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f))
        paparazzi.snapshot { ProofScreenshotFixtures.VerifyView(dark = false) }
    }

    @Test
    fun verifyArtwork_studio_en() {
        Locale.setDefault(Locale.ENGLISH)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "en", fontScale = 1f))
        paparazzi.snapshot { ProofScreenshotFixtures.VerifyView(dark = true) }
    }

    @Test
    fun verifyArtwork_de_2x() {
        Locale.setDefault(Locale.GERMAN)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f))
        paparazzi.snapshot { ProofScreenshotFixtures.VerifyView(dark = false) }
    }
}
