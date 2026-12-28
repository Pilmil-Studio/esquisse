package fr.pilmil.esquisse.ui

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Share
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.provenance.AndroidKeystoreSigner
import fr.pilmil.esquisse.provenance.AtelierIdentity
import fr.pilmil.esquisse.provenance.AtelierKeyBackup
import fr.pilmil.esquisse.provenance.AtelierMasterKey
import fr.pilmil.esquisse.provenance.Bip39DecodeResult
import fr.pilmil.esquisse.provenance.Bip39Language
import fr.pilmil.esquisse.provenance.Bip39Mnemonic
import fr.pilmil.esquisse.provenance.KnownDeviceEntry
import fr.pilmil.esquisse.provenance.OfflineQrCode
import fr.pilmil.esquisse.provenance.ProvenanceKeyBacking
import fr.pilmil.esquisse.provenance.ProvenanceVerdict
import fr.pilmil.esquisse.provenance.QrKeyPayload
import fr.pilmil.esquisse.provenance.QrKeyPayloadCodec
import fr.pilmil.esquisse.provenance.QrMatrix
import fr.pilmil.esquisse.provenance.RecoverySheetContent
import fr.pilmil.esquisse.provenance.RecoverySheetLabels
import fr.pilmil.esquisse.provenance.RecoverySheetPdfExporter
import fr.pilmil.esquisse.provenance.RestoredAtelierKeyBackup
import fr.pilmil.esquisse.provenance.RevokedDeviceEntry
import fr.pilmil.esquisse.provenance.ShortKeyId
import fr.pilmil.esquisse.provenance.TrustedKeyEntry
import fr.pilmil.esquisse.provenance.TrustedKeysStore
import fr.pilmil.esquisse.provenance.VerificationReport
import fr.pilmil.esquisse.provenance.ProofVerifier
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.security.SecureRandom
import java.util.Locale
import java.util.zip.ZipInputStream

@Immutable
private data class ProofPalette(
    val isLight: Boolean,
    val container: Color,
    val card: Color,
    val surface: Color,
    val ink: Color,
    val muted: Color,
    val accent: Color,
    val onAccent: Color,
    val danger: Color,
    val success: Color,
    val outline: Color,
    val divider: Color,
)

@Composable
private fun rememberProofPalette(): ProofPalette {
    val isLight = MaterialTheme.colorScheme.background.luminance() > 0.5f
    return remember(isLight) {
        if (isLight) {
            ProofPalette(
                isLight = true,
                container = EsquisseColors.StationeryBg,
                card = EsquisseColors.StationeryCard,
                surface = EsquisseColors.StationerySurface,
                ink = EsquisseColors.StationeryInk,
                muted = EsquisseColors.StationeryMuted,
                accent = EsquisseColors.StationeryAccentInk,
                onAccent = EsquisseColors.StationeryCard,
                danger = EsquisseColors.StationeryDanger,
                success = Color(0xFF1B6B3A),
                outline = EsquisseColors.StationeryMuted,
                divider = EsquisseColors.StationeryBorder,
            )
        } else {
            ProofPalette(
                isLight = false,
                container = EsquisseColors.StudioInk,
                card = EsquisseColors.StudioFloatingElevated,
                surface = EsquisseColors.StudioWorkspaceBg,
                ink = EsquisseColors.StudioPaperDefault,
                muted = EsquisseColors.StudioMutedLight,
                accent = EsquisseColors.StudioAccent,
                onAccent = EsquisseColors.StudioInk,
                danger = EsquisseColors.StudioDanger,
                success = Color(0xFF81DBA0),
                outline = EsquisseColors.StudioOutline,
                divider = EsquisseColors.StudioBorder,
            )
        }
    }
}

@Composable
private fun proofTextFieldColors(palette: ProofPalette) = OutlinedTextFieldDefaults.colors(
    focusedTextColor = palette.ink,
    unfocusedTextColor = palette.ink,
    focusedBorderColor = palette.accent,
    unfocusedBorderColor = palette.outline,
    focusedLabelColor = palette.accent,
    unfocusedLabelColor = palette.muted,
    cursorColor = palette.accent,
    focusedPlaceholderColor = palette.muted,
    unfocusedPlaceholderColor = palette.muted,
)

// ---------------------------------------------------------------------------
// Launchers SAF isolés pour les exports opt-in de l'Atelier
// ---------------------------------------------------------------------------

class ProvenanceLaunchersState(
    val launchExportBundle: (includeJournal: Boolean, hardwareAttestation: Boolean) -> Unit,
    val launchExportProofJson: (hardwareAttestation: Boolean) -> Unit,
    val launchExportRawJournal: () -> Unit,
    val launchExportTsq: (hardwareAttestation: Boolean) -> Unit,
    val launchImportReceipt: () -> Unit,
)

@Composable
internal fun rememberProvenanceExportLaunchers(
    controller: AtelierController,
    sheetTitle: String,
    onLaunch: () -> Unit,
): ProvenanceLaunchersState {
    val beforeLaunch by rememberUpdatedState(onLaunch)
    val context = LocalContext.current
    var pendingIncludeJournal by remember { mutableStateOf(true) }
    var pendingHardwareAttestation by remember { mutableStateOf(false) }

    val safeBase = remember(sheetTitle) {
        sheetTitle.trim().replace(Regex("[^A-Za-z0-9_-]"), "_").take(40).ifEmpty { "esquisse" }
    }

    val bundleLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/zip"),
    ) { uri ->
        if (uri != null) {
            controller.exportProofBundleToUri(
                uri = uri,
                includeJournal = pendingIncludeJournal,
                hardwareAttestation = pendingHardwareAttestation,
                onDone = { _, _ -> },
            )
        }
    }

    val jsonLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/json"),
    ) { uri ->
        if (uri != null) {
            controller.exportProofJsonToUri(
                uri = uri,
                hardwareAttestation = pendingHardwareAttestation,
                onDone = { _, _ -> },
            )
        }
    }

    val logLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        if (uri != null) {
            controller.exportRawJournalToUri(uri = uri, onDone = { _, _ -> })
        }
    }

    val tsqLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/timestamp-query"),
    ) { uri ->
        if (uri != null) {
            controller.exportTsqToUri(
                uri = uri,
                hardwareAttestation = pendingHardwareAttestation,
                onDone = { _, _ -> },
            )
        }
    }

    val receiptLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            val name = queryDisplayName(context, uri) ?: "receipt.tsr"
            controller.importTimestampReceiptFromUri(uri, name) { }
        }
    }

    return remember(controller, safeBase) {
        ProvenanceLaunchersState(
            launchExportBundle = { includeJournal, hwAttestation ->
                beforeLaunch()
                pendingIncludeJournal = includeJournal
                pendingHardwareAttestation = hwAttestation
                bundleLauncher.launch("$safeBase.esqproof")
            },
            launchExportProofJson = { hwAttestation ->
                beforeLaunch()
                pendingHardwareAttestation = hwAttestation
                jsonLauncher.launch("$safeBase.esqproof.json")
            },
            launchExportRawJournal = {
                beforeLaunch()
                logLauncher.launch("$safeBase.esqlog")
            },
            launchExportTsq = { hwAttestation ->
                beforeLaunch()
                pendingHardwareAttestation = hwAttestation
                tsqLauncher.launch("$safeBase.tsq")
            },
            launchImportReceipt = {
                beforeLaunch()
                receiptLauncher.launch(arrayOf("*/*"))
            },
        )
    }
}

// ---------------------------------------------------------------------------
// Dialogue : Ma signature d'artiste (Clé d'atelier 2 niveaux + QR + Sauvegarde + Révocation)
// ---------------------------------------------------------------------------

@Composable
fun ArtistIdentityDialog(
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val scope = rememberCoroutineScope()
    val signer = remember { AndroidKeystoreSigner() }
    val masterKey = remember(context) { AtelierMasterKey(context) }
    val keyBackup = remember { AtelierKeyBackup() }
    val pdfExporter = remember { RecoverySheetPdfExporter() }
    var wordLists by remember { mutableStateOf<Map<Bip39Language, List<String>>>(emptyMap()) }
    LaunchedEffect(context) {
        wordLists = withContext(Dispatchers.IO) { AtelierMasterKey.loadAllWordLists(context) }
    }

    var identity by remember { mutableStateOf(masterKey.loadIdentity()) }
    var currentDeviceFp by remember { mutableStateOf("") }
    var artistNameInput by rememberSaveable { mutableStateOf(identity?.artistName ?: "") }
    var selectedLanguage by rememberSaveable {
        mutableStateOf(
            identity?.wordlistLang ?: Bip39Language.forLocaleTag(Locale.getDefault().toLanguageTag()),
        )
    }
    var mnemonicWords by remember { mutableStateOf<List<String>?>(null) }
    var quizIndices by remember { mutableStateOf<Pair<Int, Int>?>(null) }
    var quizInput1 by remember { mutableStateOf("") }
    var quizInput2 by remember { mutableStateOf("") }
    var quizVerified by remember { mutableStateOf<Boolean?>(null) }
    var showRestoreMode by rememberSaveable { mutableStateOf(false) }
    var showRevokePanel by rememberSaveable { mutableStateOf(false) }
    var showPassphraseDialog by remember { mutableStateOf(false) }
    var feedbackMessage by remember { mutableStateOf<String?>(null) }

    // État de restauration
    var restoreTab by rememberSaveable { mutableIntStateOf(0) }
    var restoreWordsInput by remember { mutableStateOf("") }
    var restoreLang by rememberSaveable { mutableStateOf<Bip39Language?>(null) }
    var restoreArtistName by rememberSaveable { mutableStateOf("") }
    var restoreBackupBytes by remember { mutableStateOf<ByteArray?>(null) }
    var restoreBackupFileName by remember { mutableStateOf<String?>(null) }
    var restorePassphrase by remember { mutableStateOf("") }
    var decryptedBackup by remember { mutableStateOf<RestoredAtelierKeyBackup?>(null) }
    var restoreError by remember { mutableStateOf<String?>(null) }

    // État de révocation post-perte
    var selectedLostDeviceFp by remember { mutableStateOf<String?>(null) }
    var revokeReason by remember { mutableStateOf("") }
    var revokeWordsInput by remember { mutableStateOf("") }
    var revokeBackupBytes by remember { mutableStateOf<ByteArray?>(null) }
    var revokeBackupFileName by remember { mutableStateOf<String?>(null) }
    var revokeBackupPassphrase by remember { mutableStateOf("") }
    var revokeError by remember { mutableStateOf<String?>(null) }

    val qrPayload = remember(identity) {
        val id = identity ?: return@remember null
        QrKeyPayloadCodec.encode(id.masterFingerprintSha256, id.artistName)
    }
    val qrMatrix = remember(qrPayload) { qrPayload?.let { OfflineQrCode.encodeOrNull(it) } }

    androidx.compose.runtime.LaunchedEffect(Unit) {
        currentDeviceFp = withContext(Dispatchers.IO) {
            runCatching { signer.keyFingerprintSha256Hex() }.getOrDefault("")
        }
    }

    DisposableEffect(Unit) {
        onDispose {
            mnemonicWords = null
            restoreWordsInput = ""
            restorePassphrase = ""
            decryptedBackup?.entropy16?.fill(0)
            decryptedBackup = null
            revokeWordsInput = ""
            revokeBackupPassphrase = ""
        }
    }

    val keyCardExporter = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/json"),
    ) { uri ->
        val json = masterKey.buildPublicKeyCardJson() ?: return@rememberLauncherForActivityResult
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val ok = withContext(Dispatchers.IO) {
                runCatching {
                    context.contentResolver.openOutputStream(uri)?.use {
                        it.write(json.toByteArray(Charsets.UTF_8))
                    } != null
                }.getOrDefault(false)
            }
            feedbackMessage = context.getString(
                if (ok) R.string.prov_keycard_exported else R.string.prov_export_failed,
            )
        }
    }

    val pdfSheetExporter = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/pdf"),
    ) { uri ->
        val id = identity ?: return@rememberLauncherForActivityResult
        val words = mnemonicWords ?: return@rememberLauncherForActivityResult
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val labels = RecoverySheetLabels.fromContext(context)
            val content = RecoverySheetContent.fromIdentity(
                identity = id.copy(wordlistLang = selectedLanguage),
                words = words,
                labels = labels,
            )
            val ok = withContext(Dispatchers.IO) {
                runCatching { pdfExporter.exportToUri(context, uri, content) }.isSuccess
            }
            feedbackMessage = context.getString(
                if (ok) R.string.prov_pdf_exported else R.string.prov_export_failed,
            )
        }
    }

    var pendingBackupPassphrase by remember { mutableStateOf<CharArray?>(null) }
    val encryptedBackupExporter = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        val pass = pendingBackupPassphrase
        pendingBackupPassphrase = null
        val id = identity
        val words = mnemonicWords
        if (uri == null || pass == null || id == null || words == null) {
            pass?.fill('\u0000')
            return@rememberLauncherForActivityResult
        }
        scope.launch {
            val ok = withContext(Dispatchers.IO) {
                val list = wordLists[selectedLanguage] ?: return@withContext false
                val decoded = AtelierMasterKey.decode12(words.joinToString(" "), selectedLanguage, list)
                if (decoded !is Bip39DecodeResult.Valid) {
                    pass.fill('\u0000')
                    return@withContext false
                }
                runCatching {
                    val container = keyBackup.exportEncryptedBackup(
                        entropy16 = decoded.entropy,
                        artistName = id.artistName,
                        wordlistLang = selectedLanguage,
                        passphrase = pass,
                        createdUtc = id.createdUtc,
                    )
                    context.contentResolver.openOutputStream(uri)?.use { it.write(container) } != null
                }.getOrDefault(false)
            }
            feedbackMessage = context.getString(
                if (ok) R.string.prov_backup_exported else R.string.prov_export_failed,
            )
        }
    }

    val restoreBackupPicker = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val name = queryDisplayName(context, uri) ?: "backup.esqkey-backup"
            val bytes = withContext(Dispatchers.IO) {
                readUriBytesBounded(context, uri, MAX_KEY_OR_RECEIPT_BYTES)
            }
            if (bytes != null) {
                restoreBackupBytes = bytes
                restoreBackupFileName = name
                restoreError = null
                decryptedBackup?.entropy16?.fill(0)
                decryptedBackup = null
            } else {
                restoreError = context.getString(R.string.prov_restore_error_backup)
            }
        }
    }

    val revokeBackupPicker = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val name = queryDisplayName(context, uri) ?: "backup.esqkey-backup"
            val bytes = withContext(Dispatchers.IO) {
                readUriBytesBounded(context, uri, MAX_KEY_OR_RECEIPT_BYTES)
            }
            if (bytes != null) {
                revokeBackupBytes = bytes
                revokeBackupFileName = name
                revokeError = null
            } else {
                revokeError = context.getString(R.string.prov_restore_error_backup)
            }
        }
    }

    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(usePlatformDefaultWidth = false),
    ) {
        val palette = rememberProofPalette()
        Surface(
            color = palette.container,
            shape = RoundedCornerShape(20.dp),
            modifier = Modifier
                .fillMaxWidth(0.94f)
                .widthIn(max = 640.dp)
                .padding(vertical = 20.dp)
                .border(1.dp, palette.outline, RoundedCornerShape(20.dp)),
        ) {
            Column(modifier = Modifier.padding(16.dp)) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = stringResource(
                            if (showRestoreMode) R.string.prov_restore_title else R.string.prov_identity_title,
                        ),
                        color = palette.ink,
                        fontSize = 18.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier
                            .weight(1f)
                            .semantics { heading() },
                    )
                    IconButton(onClick = onDismiss, modifier = Modifier.size(48.dp)) {
                        Icon(
                            imageVector = Icons.Default.Close,
                            contentDescription = stringResource(R.string.prov_identity_close),
                            tint = palette.ink,
                        )
                    }
                }
                HorizontalDivider(color = palette.divider, modifier = Modifier.padding(vertical = 8.dp))

                if (showRestoreMode) {
                    ArtistRestoreContent(
                        selectedTab = restoreTab,
                        onSelectTab = {
                            restoreTab = it
                            restoreError = null
                        },
                        wordsInput = restoreWordsInput,
                        onWordsInputChange = {
                            restoreWordsInput = it
                            restoreError = null
                        },
                        selectedLanguage = restoreLang,
                        onSelectLanguage = { restoreLang = it },
                        artistName = restoreArtistName,
                        onArtistNameChange = { restoreArtistName = it },
                        backupFileName = restoreBackupFileName,
                        backupPassphrase = restorePassphrase,
                        onBackupPassphraseChange = {
                            restorePassphrase = it
                            restoreError = null
                        },
                        decryptedBackupReady = decryptedBackup != null,
                        errorMessage = restoreError,
                        onPickBackupFile = { restoreBackupPicker.launch(arrayOf("*/*")) },
                        onDecryptBackup = {
                            val bytes = restoreBackupBytes ?: return@ArtistRestoreContent
                            val pass = restorePassphrase.toCharArray()
                            restorePassphrase = ""
                            scope.launch {
                                val res = withContext(Dispatchers.IO) {
                                    runCatching { keyBackup.restoreEncryptedBackup(bytes, pass) }
                                }
                                res.onSuccess { restored ->
                                    decryptedBackup?.entropy16?.fill(0)
                                    decryptedBackup = restored
                                    restoreArtistName = restored.artistName
                                    restoreError = null
                                }.onFailure {
                                    restoreError = context.getString(R.string.prov_restore_error_backup)
                                }
                            }
                        },
                        onRestoreFromWords = {
                            val phrase = restoreWordsInput
                            val lang = restoreLang
                            val name = restoreArtistName
                            scope.launch {
                                val res = withContext(Dispatchers.IO) {
                                    masterKey.restoreFromMnemonic(
                                        rawPhrase = phrase,
                                        artistName = name,
                                        language = lang,
                                        deviceSigner = signer,
                                    )
                                }
                                res.onSuccess { restored ->
                                    identity = restored
                                    artistNameInput = restored.artistName
                                    selectedLanguage = restored.wordlistLang
                                    restoreWordsInput = ""
                                    showRestoreMode = false
                                    feedbackMessage = context.getString(R.string.prov_restore_success)
                                }.onFailure {
                                    restoreError = context.getString(R.string.prov_restore_error_words)
                                }
                            }
                        },
                        onConfirmRestoreFromBackup = {
                            val restored = decryptedBackup ?: return@ArtistRestoreContent
                            val name = restoreArtistName
                            scope.launch {
                                val res = withContext(Dispatchers.IO) {
                                    runCatching {
                                        masterKey.restoreFromEntropy(
                                            entropy16 = restored.entropy16,
                                            artistName = name,
                                            language = restored.wordlistLang,
                                            deviceSigner = signer,
                                            createdUtc = restored.createdUtc,
                                        )
                                    }
                                }
                                decryptedBackup = null
                                res.onSuccess { id ->
                                    identity = id
                                    artistNameInput = id.artistName
                                    selectedLanguage = id.wordlistLang
                                    showRestoreMode = false
                                    feedbackMessage = context.getString(R.string.prov_restore_success)
                                }.onFailure {
                                    restoreError = context.getString(R.string.prov_restore_error_backup)
                                }
                            }
                        },
                        onBack = {
                            showRestoreMode = false
                            restoreError = null
                        },
                    )
                } else {
                    ArtistIdentityContent(
                        identity = identity,
                        currentDeviceFingerprint = currentDeviceFp,
                        artistNameInput = artistNameInput,
                        onArtistNameChange = { artistNameInput = it },
                        onSaveArtistName = {
                            scope.launch {
                                val updated = withContext(Dispatchers.IO) {
                                    masterKey.updateArtistName(artistNameInput)
                                }
                                identity = updated
                                artistNameInput = updated.artistName
                                feedbackMessage = context.getString(R.string.prov_artist_name_saved)
                            }
                        },
                        selectedLanguage = selectedLanguage,
                        onSelectLanguage = { newLang ->
                            val currentWords = mnemonicWords
                            if (currentWords != null && newLang != selectedLanguage) {
                                val oldList = wordLists[selectedLanguage]
                                val newList = wordLists[newLang]
                                if (oldList != null && newList != null) {
                                    val dec = AtelierMasterKey.decode12(
                                        currentWords.joinToString(" "),
                                        selectedLanguage,
                                        oldList,
                                    )
                                    if (dec is Bip39DecodeResult.Valid) {
                                        try {
                                            mnemonicWords = AtelierMasterKey.encode12(dec.entropy, newLang, newList)
                                            quizInput1 = ""
                                            quizInput2 = ""
                                            quizVerified = null
                                        } finally {
                                            dec.entropy.fill(0)
                                        }
                                    }
                                }
                            }
                            selectedLanguage = newLang
                        },
                        qrPayload = qrPayload,
                        qrMatrix = qrMatrix,
                        mnemonicWords = mnemonicWords,
                        quizIndices = quizIndices,
                        quizInput1 = quizInput1,
                        onQuizInput1Change = {
                            quizInput1 = it
                            quizVerified = null
                        },
                        quizInput2 = quizInput2,
                        onQuizInput2Change = {
                            quizInput2 = it
                            quizVerified = null
                        },
                        quizVerified = quizVerified,
                        onVerifyQuiz = {
                            val words = mnemonicWords ?: return@ArtistIdentityContent
                            val pair = quizIndices ?: return@ArtistIdentityContent
                            val norm1 = AtelierMasterKey.normalizeWord(selectedLanguage, quizInput1)
                            val norm2 = AtelierMasterKey.normalizeWord(selectedLanguage, quizInput2)
                            val exp1 = AtelierMasterKey.normalizeWord(selectedLanguage, words[pair.first])
                            val exp2 = AtelierMasterKey.normalizeWord(selectedLanguage, words[pair.second])
                            quizVerified = norm1 == exp1 && norm2 == exp2
                        },
                        onCreateIdentity = {
                            scope.launch {
                                val created = withContext(Dispatchers.IO) {
                                    masterKey.createNewIdentity(artistNameInput, selectedLanguage, signer)
                                }
                                identity = created.identity
                                artistNameInput = created.identity.artistName
                                mnemonicWords = created.mnemonicWords
                                quizIndices = pickTwoWordIndices()
                                quizInput1 = ""
                                quizInput2 = ""
                                quizVerified = null
                            }
                        },
                        onOpenRestore = {
                            restoreArtistName = artistNameInput
                            showRestoreMode = true
                        },
                        onCopyFingerprint = {
                            val fp = identity?.masterFingerprintSha256 ?: return@ArtistIdentityContent
                            clipboard.setText(AnnotatedString(ShortKeyId.formatFingerprintGroups(fp)))
                            feedbackMessage = context.getString(R.string.prov_copied_feedback)
                        },
                        onCopyQrPayload = {
                            val payload = qrPayload ?: return@ArtistIdentityContent
                            clipboard.setText(AnnotatedString(payload))
                            feedbackMessage = context.getString(R.string.prov_copied_feedback)
                        },
                        onExportKeyCard = {
                            val base = (identity?.masterShortId ?: "esquisse").lowercase(Locale.ROOT)
                            keyCardExporter.launch("$base.esqkey.json")
                        },
                        onExportRecoveryPdf = {
                            val base = (identity?.masterShortId ?: "esquisse").lowercase(Locale.ROOT)
                            pdfSheetExporter.launch("$base-recovery.pdf")
                        },
                        onRequestEncryptedBackup = { showPassphraseDialog = true },
                        showRevokePanel = showRevokePanel,
                        onToggleRevokePanel = {
                            showRevokePanel = !showRevokePanel
                            revokeError = null
                            if (selectedLostDeviceFp == null) {
                                selectedLostDeviceFp = identity?.knownDevices
                                    ?.firstOrNull { d ->
                                        d.deviceFingerprintSha256 != currentDeviceFp &&
                                            identity?.revokedDevices?.none {
                                                it.deviceFingerprintSha256 == d.deviceFingerprintSha256
                                            } == true
                                    }?.deviceFingerprintSha256
                            }
                        },
                        selectedLostDeviceFp = selectedLostDeviceFp,
                        onSelectLostDevice = { selectedLostDeviceFp = it },
                        revokeReason = revokeReason,
                        onRevokeReasonChange = { revokeReason = it },
                        revokeWordsInput = revokeWordsInput,
                        onRevokeWordsChange = {
                            revokeWordsInput = it
                            revokeError = null
                        },
                        revokeBackupFileName = revokeBackupFileName,
                        revokeBackupPassphrase = revokeBackupPassphrase,
                        onRevokeBackupPassphraseChange = {
                            revokeBackupPassphrase = it
                            revokeError = null
                        },
                        onPickRevokeBackup = { revokeBackupPicker.launch(arrayOf("*/*")) },
                        onConfirmRevoke = {
                            val lostFp = selectedLostDeviceFp ?: return@ArtistIdentityContent
                            val reasonText = revokeReason.ifBlank {
                                context.getString(R.string.prov_revoke_reason_default)
                            }
                            val wordsRaw = revokeWordsInput
                            val backupBytes = revokeBackupBytes
                            val passChars = revokeBackupPassphrase.toCharArray()
                            revokeBackupPassphrase = ""
                            scope.launch {
                                val res = withContext(Dispatchers.IO) {
                                    runCatching {
                                        val entropy = if (backupBytes != null && passChars.isNotEmpty()) {
                                            keyBackup.restoreEncryptedBackup(backupBytes, passChars).entropy16
                                        } else {
                                            passChars.fill('\u0000')
                                            val dec = AtelierMasterKey.detectAndDecode12(wordsRaw, wordLists)
                                            require(dec is Bip39DecodeResult.Valid) { "invalid_words" }
                                            dec.entropy
                                        }
                                        masterKey.revokeLostDevice(entropy, lostFp, reasonText)
                                    }
                                }
                                res.onSuccess { updated ->
                                    identity = updated
                                    revokeWordsInput = ""
                                    revokeBackupBytes = null
                                    revokeBackupFileName = null
                                    showRevokePanel = false
                                    revokeError = null
                                    feedbackMessage = context.getString(R.string.prov_revoke_success)
                                }.onFailure {
                                    revokeError = context.getString(R.string.prov_revoke_error_mismatch)
                                }
                            }
                        },
                        revokeError = revokeError,
                        feedbackMessage = feedbackMessage,
                    )
                }
            }
        }
    }

    if (showPassphraseDialog) {
        KeyBackupPassphraseDialog(
            onDismiss = { showPassphraseDialog = false },
            onConfirm = { chars ->
                showPassphraseDialog = false
                pendingBackupPassphrase = chars
                val base = (identity?.masterShortId ?: "esquisse").lowercase(Locale.ROOT)
                encryptedBackupExporter.launch("$base.esqkey-backup")
            },
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun ArtistIdentityContent(
    identity: AtelierIdentity?,
    currentDeviceFingerprint: String,
    artistNameInput: String,
    onArtistNameChange: (String) -> Unit,
    onSaveArtistName: () -> Unit,
    selectedLanguage: Bip39Language,
    onSelectLanguage: (Bip39Language) -> Unit,
    qrPayload: String?,
    qrMatrix: QrMatrix?,
    mnemonicWords: List<String>? = null,
    quizIndices: Pair<Int, Int>? = null,
    quizInput1: String = "",
    onQuizInput1Change: (String) -> Unit = {},
    quizInput2: String = "",
    onQuizInput2Change: (String) -> Unit = {},
    quizVerified: Boolean? = null,
    onVerifyQuiz: () -> Unit = {},
    onCreateIdentity: () -> Unit = {},
    onOpenRestore: () -> Unit = {},
    onCopyFingerprint: () -> Unit = {},
    onCopyQrPayload: () -> Unit = {},
    onExportKeyCard: () -> Unit = {},
    onExportRecoveryPdf: () -> Unit = {},
    onRequestEncryptedBackup: () -> Unit = {},
    showRevokePanel: Boolean = false,
    onToggleRevokePanel: () -> Unit = {},
    selectedLostDeviceFp: String? = null,
    onSelectLostDevice: (String) -> Unit = {},
    revokeReason: String = "",
    onRevokeReasonChange: (String) -> Unit = {},
    revokeWordsInput: String = "",
    onRevokeWordsChange: (String) -> Unit = {},
    revokeBackupFileName: String? = null,
    revokeBackupPassphrase: String = "",
    onRevokeBackupPassphraseChange: (String) -> Unit = {},
    onPickRevokeBackup: () -> Unit = {},
    onConfirmRevoke: () -> Unit = {},
    revokeError: String? = null,
    feedbackMessage: String? = null,
    modifier: Modifier = Modifier,
) {
    val palette = rememberProofPalette()
    val fieldColors = proofTextFieldColors(palette)
    val scroll = rememberScrollState()

    Column(
        verticalArrangement = Arrangement.spacedBy(12.dp),
        modifier = modifier
            .fillMaxWidth()
            .verticalScroll(scroll)
            .padding(top = 8.dp, bottom = 4.dp),
    ) {
        if (feedbackMessage != null) {
            StatusBanner(
                icon = Icons.Default.Check,
                text = feedbackMessage,
                tint = palette.success,
                palette = palette,
                isLiveRegion = true,
            )
        }

        if (identity == null) {
            Text(
                text = stringResource(R.string.prov_identity_intro),
                color = palette.muted,
                fontSize = 13.sp,
            )
            OutlinedTextField(
                value = artistNameInput,
                onValueChange = onArtistNameChange,
                singleLine = true,
                label = { Text(stringResource(R.string.prov_artist_name_label)) },
                placeholder = { Text(stringResource(R.string.prov_artist_name_hint)) },
                colors = fieldColors,
                modifier = Modifier.fillMaxWidth(),
            )
            Bip39LanguageSelector(
                selectedLanguage = selectedLanguage,
                includeAuto = false,
                onSelect = { it?.let(onSelectLanguage) },
                palette = palette,
            )
            Button(
                onClick = onCreateIdentity,
                colors = ButtonDefaults.buttonColors(
                    containerColor = palette.accent,
                    contentColor = palette.onAccent,
                ),
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.prov_create_identity_button))
            }
            OutlinedButton(
                onClick = onOpenRestore,
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.prov_open_restore_button), color = palette.ink)
            }
        } else {
            // Nom d'artiste éditable + enregistrement
            Column(
                verticalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                OutlinedTextField(
                    value = artistNameInput,
                    onValueChange = onArtistNameChange,
                    singleLine = true,
                    label = { Text(stringResource(R.string.prov_artist_name_label)) },
                    placeholder = { Text(stringResource(R.string.prov_artist_name_hint)) },
                    colors = fieldColors,
                    modifier = Modifier.fillMaxWidth(),
                )
                Button(
                    onClick = onSaveArtistName,
                    colors = ButtonDefaults.buttonColors(
                        containerColor = palette.accent,
                        contentColor = palette.onAccent,
                    ),
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 48.dp),
                ) {
                    Text(stringResource(R.string.prov_artist_name_save))
                }
            }

            // QR code hors ligne + nom en clair dessous + ID court + empreinte
            Surface(
                color = palette.card,
                shape = RoundedCornerShape(14.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .border(1.dp, palette.outline, RoundedCornerShape(14.dp)),
            ) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                    modifier = Modifier.padding(14.dp),
                ) {
                    Text(
                        text = stringResource(R.string.prov_public_qr_heading),
                        color = palette.ink,
                        fontSize = 14.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier
                            .fillMaxWidth()
                            .semantics { heading() },
                    )
                    if (qrMatrix != null) {
                        val qrCd = if (identity.artistName.isNotBlank()) {
                            stringResource(R.string.prov_public_qr_cd_fmt, identity.artistName, identity.masterShortId)
                        } else {
                            stringResource(R.string.prov_public_qr_cd_anon_fmt, identity.masterShortId)
                        }
                        OfflineQrCodeView(
                            matrix = qrMatrix,
                            contentDescriptionText = qrCd,
                            modifier = Modifier.size(188.dp),
                        )
                    }
                    if (identity.artistName.isNotBlank()) {
                        Text(
                            text = identity.artistName,
                            color = palette.ink,
                            fontSize = 16.sp,
                            fontWeight = FontWeight.Bold,
                            textAlign = TextAlign.Center,
                        )
                    }
                    Text(
                        text = "${stringResource(R.string.prov_short_id_label)}: ${identity.masterShortId}",
                        color = palette.accent,
                        fontSize = 13.sp,
                        fontFamily = FontFamily.Monospace,
                        fontWeight = FontWeight.SemiBold,
                        textAlign = TextAlign.Center,
                    )
                    Column(
                        verticalArrangement = Arrangement.spacedBy(4.dp),
                        modifier = Modifier
                            .fillMaxWidth()
                            .semantics(mergeDescendants = true) {},
                    ) {
                        Text(
                            text = stringResource(R.string.prov_fingerprint_label),
                            color = palette.muted,
                            fontSize = 12.sp,
                        )
                        Text(
                            text = ShortKeyId.formatFingerprintGroups(identity.masterFingerprintSha256),
                            color = palette.ink,
                            fontSize = 12.sp,
                            fontFamily = FontFamily.Monospace,
                        )
                    }
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        OutlinedButton(
                            onClick = onCopyFingerprint,
                            modifier = Modifier.heightIn(min = 48.dp),
                        ) {
                            Text(stringResource(R.string.prov_copy_fingerprint), color = palette.ink)
                        }
                        if (qrPayload != null) {
                            OutlinedButton(
                                onClick = onCopyQrPayload,
                                modifier = Modifier.heightIn(min = 48.dp),
                            ) {
                                Text(stringResource(R.string.prov_copy_qr), color = palette.ink)
                            }
                        }
                    }
                    Button(
                        onClick = onExportKeyCard,
                        colors = ButtonDefaults.buttonColors(
                            containerColor = palette.accent,
                            contentColor = palette.onAccent,
                        ),
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = 48.dp),
                    ) {
                        Icon(Icons.Default.Share, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(8.dp))
                        Text(stringResource(R.string.prov_export_keycard))
                    }
                }
            }

            // Assistant de sauvegarde 12 mots (en mémoire uniquement après création)
            if (mnemonicWords != null && mnemonicWords.size == Bip39Mnemonic.WORD_COUNT_12) {
                Surface(
                    color = palette.card,
                    shape = RoundedCornerShape(14.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .border(1.dp, palette.accent, RoundedCornerShape(14.dp)),
                ) {
                    Column(
                        verticalArrangement = Arrangement.spacedBy(10.dp),
                        modifier = Modifier.padding(14.dp),
                    ) {
                        Text(
                            text = stringResource(R.string.prov_backup_heading),
                            color = palette.ink,
                            fontSize = 14.sp,
                            fontWeight = FontWeight.SemiBold,
                            modifier = Modifier.semantics { heading() },
                        )
                        Text(
                            text = stringResource(R.string.prov_backup_warning),
                            color = palette.muted,
                            fontSize = 12.sp,
                        )
                        Bip39LanguageSelector(
                            selectedLanguage = selectedLanguage,
                            includeAuto = false,
                            onSelect = { it?.let(onSelectLanguage) },
                            palette = palette,
                        )
                        MnemonicWordsGrid(words = mnemonicWords, palette = palette)

                        if (quizIndices != null) {
                            HorizontalDivider(color = palette.divider)
                            Text(
                                text = stringResource(R.string.prov_quiz_heading),
                                color = palette.ink,
                                fontSize = 13.sp,
                                fontWeight = FontWeight.SemiBold,
                                modifier = Modifier.semantics { heading() },
                            )
                            Text(
                                text = stringResource(
                                    R.string.prov_quiz_prompt_fmt,
                                    quizIndices.first + 1,
                                    quizIndices.second + 1,
                                ),
                                color = palette.muted,
                                fontSize = 12.sp,
                            )
                            Column(
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                                modifier = Modifier.fillMaxWidth(),
                            ) {
                                OutlinedTextField(
                                    value = quizInput1,
                                    onValueChange = onQuizInput1Change,
                                    singleLine = true,
                                    label = {
                                        Text(stringResource(R.string.prov_quiz_word_label_fmt, quizIndices.first + 1))
                                    },
                                    colors = fieldColors,
                                    modifier = Modifier.fillMaxWidth(),
                                )
                                OutlinedTextField(
                                    value = quizInput2,
                                    onValueChange = onQuizInput2Change,
                                    singleLine = true,
                                    label = {
                                        Text(stringResource(R.string.prov_quiz_word_label_fmt, quizIndices.second + 1))
                                    },
                                    colors = fieldColors,
                                    modifier = Modifier.fillMaxWidth(),
                                )
                            }
                            OutlinedButton(
                                onClick = onVerifyQuiz,
                                modifier = Modifier.heightIn(min = 48.dp),
                            ) {
                                Text(stringResource(R.string.prov_quiz_verify_button), color = palette.ink)
                            }
                            if (quizVerified == true) {
                                StatusBanner(
                                    icon = Icons.Default.Check,
                                    text = stringResource(R.string.prov_quiz_confirmed),
                                    tint = palette.success,
                                    palette = palette,
                                    isLiveRegion = true,
                                )
                            } else if (quizVerified == false) {
                                StatusBanner(
                                    icon = Icons.Default.Warning,
                                    text = stringResource(R.string.prov_quiz_mismatch),
                                    tint = palette.danger,
                                    palette = palette,
                                    isLiveRegion = true,
                                )
                            }
                        }

                        Button(
                            onClick = onExportRecoveryPdf,
                            colors = ButtonDefaults.buttonColors(
                                containerColor = palette.accent,
                                contentColor = palette.onAccent,
                            ),
                            modifier = Modifier
                                .fillMaxWidth()
                                .heightIn(min = 48.dp),
                        ) {
                            Text(stringResource(R.string.prov_export_pdf_sheet))
                        }
                        OutlinedButton(
                            onClick = onRequestEncryptedBackup,
                            modifier = Modifier
                                .fillMaxWidth()
                                .heightIn(min = 48.dp),
                        ) {
                            Icon(Icons.Default.Lock, contentDescription = null, modifier = Modifier.size(18.dp))
                            Spacer(Modifier.width(8.dp))
                            Text(stringResource(R.string.prov_export_encrypted_backup), color = palette.ink)
                        }
                    }
                }
            }

            // Appareils autorisés & révocation post-perte
            DevicesAndRevocationSection(
                identity = identity,
                currentDeviceFingerprint = currentDeviceFingerprint,
                showRevokePanel = showRevokePanel,
                onToggleRevokePanel = onToggleRevokePanel,
                selectedLostDeviceFp = selectedLostDeviceFp,
                onSelectLostDevice = onSelectLostDevice,
                revokeReason = revokeReason,
                onRevokeReasonChange = onRevokeReasonChange,
                revokeWordsInput = revokeWordsInput,
                onRevokeWordsChange = onRevokeWordsChange,
                revokeBackupFileName = revokeBackupFileName,
                revokeBackupPassphrase = revokeBackupPassphrase,
                onRevokeBackupPassphraseChange = onRevokeBackupPassphraseChange,
                onPickRevokeBackup = onPickRevokeBackup,
                onConfirmRevoke = onConfirmRevoke,
                revokeError = revokeError,
                palette = palette,
                fieldColors = fieldColors,
            )

            OutlinedButton(
                onClick = onOpenRestore,
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.prov_open_restore_button), color = palette.ink)
            }
        }
    }
}

@Composable
private fun DevicesAndRevocationSection(
    identity: AtelierIdentity,
    currentDeviceFingerprint: String,
    showRevokePanel: Boolean,
    onToggleRevokePanel: () -> Unit,
    selectedLostDeviceFp: String?,
    onSelectLostDevice: (String) -> Unit,
    revokeReason: String,
    onRevokeReasonChange: (String) -> Unit,
    revokeWordsInput: String,
    onRevokeWordsChange: (String) -> Unit,
    revokeBackupFileName: String?,
    revokeBackupPassphrase: String,
    onRevokeBackupPassphraseChange: (String) -> Unit,
    onPickRevokeBackup: () -> Unit,
    onConfirmRevoke: () -> Unit,
    revokeError: String?,
    palette: ProofPalette,
    fieldColors: androidx.compose.material3.TextFieldColors,
) {
    val revokedMap = remember(identity.revokedDevices) {
        identity.revokedDevices.associateBy { it.deviceFingerprintSha256 }
    }
    val revocableDevices = remember(identity.knownDevices, currentDeviceFingerprint, revokedMap) {
        identity.knownDevices.filter {
            it.deviceFingerprintSha256 != currentDeviceFingerprint &&
                it.deviceFingerprintSha256 !in revokedMap
        }
    }

    Surface(
        color = palette.card,
        shape = RoundedCornerShape(14.dp),
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, palette.outline, RoundedCornerShape(14.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier.padding(14.dp),
        ) {
            Text(
                text = stringResource(R.string.prov_devices_heading),
                color = palette.ink,
                fontSize = 14.sp,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.semantics { heading() },
            )
            Text(
                text = pluralStringResource(
                    R.plurals.prov_known_devices_count,
                    identity.knownDevices.size,
                    identity.knownDevices.size,
                ),
                color = palette.muted,
                fontSize = 12.sp,
            )
            if (identity.revokedDevices.isNotEmpty()) {
                Text(
                    text = pluralStringResource(
                        R.plurals.prov_revoked_devices_count,
                        identity.revokedDevices.size,
                        identity.revokedDevices.size,
                    ),
                    color = palette.danger,
                    fontSize = 12.sp,
                )
            }

            identity.knownDevices.forEach { device ->
                val isCurrent = device.deviceFingerprintSha256 == currentDeviceFingerprint
                val isRevoked = device.deviceFingerprintSha256 in revokedMap
                DeviceRow(
                    device = device,
                    isCurrent = isCurrent,
                    isRevoked = isRevoked,
                    palette = palette,
                )
            }

            OutlinedButton(
                onClick = onToggleRevokePanel,
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
            ) {
                Icon(Icons.Default.Warning, contentDescription = null, tint = palette.danger, modifier = Modifier.size(18.dp))
                Spacer(Modifier.width(8.dp))
                Text(stringResource(R.string.prov_report_lost_button), color = palette.ink)
            }

            if (showRevokePanel) {
                HorizontalDivider(color = palette.divider)
                Text(
                    text = stringResource(R.string.prov_revoke_heading),
                    color = palette.ink,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.semantics { heading() },
                )
                if (revocableDevices.isEmpty()) {
                    Text(
                        text = stringResource(R.string.prov_revoke_no_other_devices),
                        color = palette.muted,
                        fontSize = 12.sp,
                    )
                } else {
                    Text(
                        text = stringResource(R.string.prov_revoke_desc),
                        color = palette.muted,
                        fontSize = 12.sp,
                    )
                    Column(
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier
                            .fillMaxWidth()
                            .selectableGroup(),
                    ) {
                        revocableDevices.forEach { dev ->
                            val chosen = dev.deviceFingerprintSha256 == selectedLostDeviceFp
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = 48.dp)
                                    .clip(RoundedCornerShape(10.dp))
                                    .background(palette.surface)
                                    .border(
                                        width = if (chosen) 1.5.dp else 1.dp,
                                        color = if (chosen) palette.accent else palette.outline,
                                        shape = RoundedCornerShape(10.dp),
                                    )
                                    .selectable(
                                        selected = chosen,
                                        role = Role.RadioButton,
                                        onClick = { onSelectLostDevice(dev.deviceFingerprintSha256) },
                                    )
                                    .padding(horizontal = 10.dp, vertical = 6.dp),
                            ) {
                                Icon(
                                    imageVector = if (chosen) Icons.Default.Check else Icons.Default.Lock,
                                    contentDescription = null,
                                    tint = if (chosen) palette.accent else palette.muted,
                                    modifier = Modifier.size(18.dp),
                                )
                                Text(
                                    text = "${dev.deviceShortId} (${backingLabel(dev.deviceBacking)})",
                                    color = palette.ink,
                                    fontSize = 12.sp,
                                    fontFamily = FontFamily.Monospace,
                                )
                            }
                        }
                    }
                    OutlinedTextField(
                        value = revokeReason,
                        onValueChange = onRevokeReasonChange,
                        singleLine = true,
                        label = { Text(stringResource(R.string.prov_revoke_reason_label)) },
                        colors = fieldColors,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    OutlinedTextField(
                        value = revokeWordsInput,
                        onValueChange = onRevokeWordsChange,
                        minLines = 2,
                        label = { Text(stringResource(R.string.prov_revoke_with_words_label)) },
                        colors = fieldColors,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    OutlinedButton(
                        onClick = onPickRevokeBackup,
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = 48.dp),
                    ) {
                        Text(
                            text = revokeBackupFileName ?: stringResource(R.string.prov_revoke_with_backup_button),
                            color = palette.ink,
                        )
                    }
                    if (revokeBackupFileName != null) {
                        OutlinedTextField(
                            value = revokeBackupPassphrase,
                            onValueChange = onRevokeBackupPassphraseChange,
                            singleLine = true,
                            visualTransformation = PasswordVisualTransformation(),
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                            label = { Text(stringResource(R.string.prov_restore_backup_passphrase)) },
                            colors = fieldColors,
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }
                    if (revokeError != null) {
                        StatusBanner(
                            icon = Icons.Default.Warning,
                            text = revokeError,
                            tint = palette.danger,
                            palette = palette,
                            isLiveRegion = true,
                        )
                    }
                    Button(
                        onClick = onConfirmRevoke,
                        enabled = selectedLostDeviceFp != null &&
                            (revokeWordsInput.isNotBlank() ||
                                (revokeBackupFileName != null && revokeBackupPassphrase.isNotEmpty())),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = palette.danger,
                            contentColor = palette.onAccent,
                        ),
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = 48.dp),
                    ) {
                        Text(stringResource(R.string.prov_revoke_confirm_button))
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DeviceRow(
    device: KnownDeviceEntry,
    isCurrent: Boolean,
    isRevoked: Boolean,
    palette: ProofPalette,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        modifier = Modifier
            .fillMaxWidth()
            .semantics(mergeDescendants = true) {}
            .clip(RoundedCornerShape(10.dp))
            .background(palette.surface)
            .padding(horizontal = 10.dp, vertical = 8.dp),
    ) {
        Icon(
            imageVector = if (isRevoked) Icons.Default.Warning else Icons.Default.Lock,
            contentDescription = null,
            tint = if (isRevoked) palette.danger else palette.accent,
            modifier = Modifier.size(16.dp),
        )
        Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(
                text = device.deviceShortId,
                color = palette.ink,
                fontSize = 12.sp,
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.SemiBold,
            )
            Text(
                text = backingLabel(device.deviceBacking),
                color = palette.muted,
                fontSize = 11.sp,
            )
            if (isCurrent || isRevoked) {
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(2.dp),
                ) {
                    if (isCurrent) {
                        Text(
                            text = stringResource(R.string.prov_device_current_tag),
                            color = palette.success,
                            fontSize = 11.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                    }
                    if (isRevoked) {
                        Text(
                            text = stringResource(R.string.prov_device_revoked_tag),
                            color = palette.danger,
                            fontSize = 11.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun MnemonicWordsGrid(
    words: List<String>,
    palette: ProofPalette,
) {
    val large = LocalDensity.current.fontScale >= 1.5f
    BoxWithConstraints(modifier = Modifier.fillMaxWidth()) {
        val singleCol = maxWidth < 300.dp || large
        val cols = if (singleCol) 1 else 2
        val rows = (words.size + cols - 1) / cols
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            for (r in 0 until rows) {
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    for (c in 0 until cols) {
                        val idx = if (singleCol) r else c * rows + r
                        if (idx < words.size) {
                            val word = words[idx]
                            val cd = stringResource(R.string.prov_word_item_cd_fmt, idx + 1, word)
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(6.dp),
                                modifier = Modifier
                                    .weight(1f)
                                    .clip(RoundedCornerShape(8.dp))
                                    .background(palette.surface)
                                    .border(1.dp, palette.outline, RoundedCornerShape(8.dp))
                                    .semantics(mergeDescendants = true) {
                                        contentDescription = cd
                                    }
                                    .padding(horizontal = 10.dp, vertical = 8.dp),
                            ) {
                                Text(
                                    text = (idx + 1).toString().padStart(2, '0'),
                                    color = palette.accent,
                                    fontSize = 12.sp,
                                    fontFamily = FontFamily.Monospace,
                                    fontWeight = FontWeight.Bold,
                                )
                                Text(
                                    text = word,
                                    color = palette.ink,
                                    fontSize = 13.sp,
                                    fontWeight = FontWeight.Medium,
                                )
                            }
                        } else {
                            Spacer(modifier = Modifier.weight(1f))
                        }
                    }
                }
            }
        }
    }
}

@Composable
internal fun OfflineQrCodeView(
    matrix: QrMatrix,
    contentDescriptionText: String,
    modifier: Modifier = Modifier,
) {
    val quiet = OfflineQrCode.QUIET_ZONE_MODULES
    Box(
        modifier = modifier
            .background(Color.White, RoundedCornerShape(10.dp))
            .border(1.dp, EsquisseColors.StationeryMuted, RoundedCornerShape(10.dp))
            .semantics { contentDescription = contentDescriptionText },
    ) {
        Canvas(modifier = Modifier.matchParentSize()) {
            drawRect(color = Color.White)
            val totalModules = matrix.size + quiet * 2
            val cellSize = minOf(size.width, size.height) / totalModules.toFloat()
            val originX = (size.width - totalModules * cellSize) / 2f + quiet * cellSize
            val originY = (size.height - totalModules * cellSize) / 2f + quiet * cellSize
            for (y in 0 until matrix.size) {
                for (x in 0 until matrix.size) {
                    if (matrix.isDark(x, y)) {
                        drawRect(
                            color = EsquisseColors.StationeryInk,
                            topLeft = Offset(originX + x * cellSize, originY + y * cellSize),
                            size = Size(cellSize + 0.5f, cellSize + 0.5f),
                        )
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Bip39LanguageSelector(
    selectedLanguage: Bip39Language?,
    includeAuto: Boolean,
    onSelect: (Bip39Language?) -> Unit,
    palette: ProofPalette,
) {
    Column(verticalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        Text(
            text = stringResource(R.string.prov_bip39_language_label),
            color = palette.muted,
            fontSize = 12.sp,
        )
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier
                .fillMaxWidth()
                .selectableGroup(),
        ) {
            if (includeAuto) {
                LanguageChip(
                    label = stringResource(R.string.prov_restore_auto_lang),
                    chosen = selectedLanguage == null,
                    palette = palette,
                    onClick = { onSelect(null) },
                )
            }
            Bip39Language.entries.forEach { lang ->
                LanguageChip(
                    label = lang.displayName,
                    chosen = selectedLanguage == lang,
                    palette = palette,
                    onClick = { onSelect(lang) },
                )
            }
        }
    }
}

@Composable
private fun LanguageChip(
    label: String,
    chosen: Boolean,
    palette: ProofPalette,
    onClick: () -> Unit,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .minimumInteractiveComponentSize()
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(if (chosen) palette.accent else palette.surface)
            .border(
                width = 1.dp,
                color = if (chosen) palette.accent else palette.outline,
                shape = RoundedCornerShape(10.dp),
            )
            .selectable(
                selected = chosen,
                role = Role.RadioButton,
                onClick = onClick,
            )
            .padding(horizontal = 10.dp, vertical = 6.dp),
    ) {
        Text(
            text = label,
            color = if (chosen) palette.onAccent else palette.ink,
            fontSize = 12.sp,
            fontWeight = if (chosen) FontWeight.SemiBold else FontWeight.Normal,
        )
    }
}

// ---------------------------------------------------------------------------
// Vue de restauration (2 onglets ≥ 48 dp + Nom d'artiste éditable)
// ---------------------------------------------------------------------------

@Composable
internal fun ArtistRestoreContent(
    selectedTab: Int,
    onSelectTab: (Int) -> Unit,
    wordsInput: String,
    onWordsInputChange: (String) -> Unit,
    selectedLanguage: Bip39Language?,
    onSelectLanguage: (Bip39Language?) -> Unit,
    artistName: String,
    onArtistNameChange: (String) -> Unit,
    backupFileName: String?,
    backupPassphrase: String,
    onBackupPassphraseChange: (String) -> Unit,
    decryptedBackupReady: Boolean,
    errorMessage: String?,
    onPickBackupFile: () -> Unit = {},
    onDecryptBackup: () -> Unit = {},
    onRestoreFromWords: () -> Unit = {},
    onConfirmRestoreFromBackup: () -> Unit = {},
    onBack: () -> Unit = {},
    modifier: Modifier = Modifier,
) {
    val palette = rememberProofPalette()
    val fieldColors = proofTextFieldColors(palette)
    val scroll = rememberScrollState()

    Column(
        verticalArrangement = Arrangement.spacedBy(12.dp),
        modifier = modifier
            .fillMaxWidth()
            .verticalScroll(scroll)
            .padding(top = 4.dp, bottom = 4.dp),
    ) {
        // 2 onglets >= 48 dp (empilés en très grande police pour éviter la coupure de mot)
        val largeTabs = LocalDensity.current.fontScale >= 1.5f
        if (largeTabs) {
            Column(
                verticalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .selectableGroup(),
            ) {
                RestoreTabButton(
                    label = stringResource(R.string.prov_restore_tab_words),
                    chosen = selectedTab == 0,
                    palette = palette,
                    onClick = { onSelectTab(0) },
                    modifier = Modifier.fillMaxWidth(),
                )
                RestoreTabButton(
                    label = stringResource(R.string.prov_restore_tab_backup),
                    chosen = selectedTab == 1,
                    palette = palette,
                    onClick = { onSelectTab(1) },
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        } else {
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .selectableGroup(),
            ) {
                RestoreTabButton(
                    label = stringResource(R.string.prov_restore_tab_words),
                    chosen = selectedTab == 0,
                    palette = palette,
                    onClick = { onSelectTab(0) },
                    modifier = Modifier.weight(1f),
                )
                RestoreTabButton(
                    label = stringResource(R.string.prov_restore_tab_backup),
                    chosen = selectedTab == 1,
                    palette = palette,
                    onClick = { onSelectTab(1) },
                    modifier = Modifier.weight(1f),
                )
            }
        }

        if (selectedTab == 0) {
            OutlinedTextField(
                value = wordsInput,
                onValueChange = onWordsInputChange,
                minLines = 3,
                label = { Text(stringResource(R.string.prov_restore_words_label)) },
                placeholder = { Text(stringResource(R.string.prov_restore_words_hint)) },
                colors = fieldColors,
                modifier = Modifier.fillMaxWidth(),
            )
            Bip39LanguageSelector(
                selectedLanguage = selectedLanguage,
                includeAuto = true,
                onSelect = onSelectLanguage,
                palette = palette,
            )
            OutlinedTextField(
                value = artistName,
                onValueChange = onArtistNameChange,
                singleLine = true,
                label = { Text(stringResource(R.string.prov_artist_name_label)) },
                placeholder = { Text(stringResource(R.string.prov_artist_name_hint)) },
                colors = fieldColors,
                modifier = Modifier.fillMaxWidth(),
            )
            if (errorMessage != null) {
                StatusBanner(
                    icon = Icons.Default.Warning,
                    text = errorMessage,
                    tint = palette.danger,
                    palette = palette,
                    isLiveRegion = true,
                )
            }
            Button(
                onClick = onRestoreFromWords,
                enabled = wordsInput.isNotBlank(),
                colors = ButtonDefaults.buttonColors(
                    containerColor = palette.accent,
                    contentColor = palette.onAccent,
                ),
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.prov_restore_confirm_button))
            }
        } else {
            OutlinedButton(
                onClick = onPickBackupFile,
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
            ) {
                Text(
                    text = if (backupFileName != null) {
                        stringResource(R.string.prov_restore_backup_loaded_fmt, backupFileName)
                    } else {
                        stringResource(R.string.prov_restore_pick_backup)
                    },
                    color = palette.ink,
                )
            }
            OutlinedTextField(
                value = backupPassphrase,
                onValueChange = onBackupPassphraseChange,
                singleLine = true,
                visualTransformation = PasswordVisualTransformation(),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                label = { Text(stringResource(R.string.prov_restore_backup_passphrase)) },
                colors = fieldColors,
                modifier = Modifier.fillMaxWidth(),
            )
            if (!decryptedBackupReady) {
                Button(
                    onClick = onDecryptBackup,
                    enabled = backupFileName != null && backupPassphrase.isNotEmpty(),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = palette.accent,
                        contentColor = palette.onAccent,
                    ),
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 48.dp),
                ) {
                    Text(stringResource(R.string.prov_restore_decrypt_button))
                }
            } else {
                OutlinedTextField(
                    value = artistName,
                    onValueChange = onArtistNameChange,
                    singleLine = true,
                    label = { Text(stringResource(R.string.prov_artist_name_label)) },
                    placeholder = { Text(stringResource(R.string.prov_artist_name_hint)) },
                    colors = fieldColors,
                    modifier = Modifier.fillMaxWidth(),
                )
                Button(
                    onClick = onConfirmRestoreFromBackup,
                    colors = ButtonDefaults.buttonColors(
                        containerColor = palette.accent,
                        contentColor = palette.onAccent,
                    ),
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 48.dp),
                ) {
                    Text(stringResource(R.string.prov_restore_confirm_button))
                }
            }
            if (errorMessage != null) {
                StatusBanner(
                    icon = Icons.Default.Warning,
                    text = errorMessage,
                    tint = palette.danger,
                    palette = palette,
                    isLiveRegion = true,
                )
            }
        }

        TextButton(
            onClick = onBack,
            modifier = Modifier.heightIn(min = 48.dp),
        ) {
            Text(stringResource(R.string.prov_back_to_identity), color = palette.muted)
        }
    }
}

@Composable
private fun RestoreTabButton(
    label: String,
    chosen: Boolean,
    palette: ProofPalette,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Row(
        horizontalArrangement = Arrangement.Center,
        verticalAlignment = Alignment.CenterVertically,
        modifier = modifier
            .minimumInteractiveComponentSize()
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(if (chosen) palette.accent else palette.surface)
            .border(1.dp, if (chosen) palette.accent else palette.outline, RoundedCornerShape(10.dp))
            .selectable(
                selected = chosen,
                role = Role.Tab,
                onClick = onClick,
            )
            .padding(horizontal = 10.dp, vertical = 6.dp),
    ) {
        Text(
            text = label,
            color = if (chosen) palette.onAccent else palette.ink,
            fontSize = 13.sp,
            fontWeight = if (chosen) FontWeight.SemiBold else FontWeight.Normal,
            textAlign = TextAlign.Center,
        )
    }
}

// ---------------------------------------------------------------------------
// Dialogue mot de passe sauvegarde chiffrée .esqkey-backup
// ---------------------------------------------------------------------------

@Composable
private fun KeyBackupPassphraseDialog(
    onDismiss: () -> Unit,
    onConfirm: (CharArray) -> Unit,
) {
    var passphrase by remember { mutableStateOf("") }
    var confirmation by remember { mutableStateOf("") }
    val palette = rememberProofPalette()

    DisposableEffect(Unit) {
        onDispose {
            passphrase = ""
            confirmation = ""
        }
    }

    val tooShort = passphrase.isNotEmpty() && passphrase.length < AtelierKeyBackup.MIN_PASSPHRASE_LENGTH
    val mismatch = confirmation.isNotEmpty() && passphrase != confirmation
    val valid = passphrase.length >= AtelierKeyBackup.MIN_PASSPHRASE_LENGTH && passphrase == confirmation

    AlertDialog(
        onDismissRequest = {
            passphrase = ""
            confirmation = ""
            onDismiss()
        },
        containerColor = palette.container,
        title = {
            Text(
                text = stringResource(R.string.prov_backup_passphrase_title),
                color = palette.ink,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier
                    .widthIn(max = 420.dp)
                    .verticalScroll(rememberScrollState()),
            ) {
                Text(
                    text = stringResource(R.string.prov_backup_passphrase_desc),
                    color = palette.muted,
                    fontSize = 13.sp,
                )
                OutlinedTextField(
                    value = passphrase,
                    onValueChange = { passphrase = it },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                    label = { Text(stringResource(R.string.prov_backup_passphrase_label)) },
                    isError = tooShort,
                    supportingText = if (tooShort) {
                        { Text(stringResource(R.string.prov_backup_passphrase_too_short)) }
                    } else {
                        null
                    },
                    colors = proofTextFieldColors(palette),
                    modifier = Modifier.fillMaxWidth(),
                )
                OutlinedTextField(
                    value = confirmation,
                    onValueChange = { confirmation = it },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                    label = { Text(stringResource(R.string.prov_backup_passphrase_confirm)) },
                    isError = mismatch,
                    supportingText = if (mismatch) {
                        { Text(stringResource(R.string.prov_backup_passphrase_mismatch)) }
                    } else {
                        null
                    },
                    colors = proofTextFieldColors(palette),
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        },
        confirmButton = {
            Button(
                enabled = valid,
                onClick = {
                    val chars = passphrase.toCharArray()
                    passphrase = ""
                    confirmation = ""
                    onConfirm(chars)
                },
                colors = ButtonDefaults.buttonColors(
                    containerColor = palette.accent,
                    contentColor = palette.onAccent,
                ),
                modifier = Modifier.heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.prov_export_encrypted_backup))
            }
        },
        dismissButton = {
            TextButton(
                onClick = {
                    passphrase = ""
                    confirmation = ""
                    onDismiss()
                },
                modifier = Modifier.heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.action_cancel), color = palette.muted)
            }
        },
    )
}

// ---------------------------------------------------------------------------
// Dialogue : Vérifier une œuvre (Niveau 1 + Rejeu Niveau 2 + Carnet local)
// ---------------------------------------------------------------------------

@Composable
fun VerifyArtworkDialog(
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val workDir = remember(context) {
        File(context.cacheDir, "verify_inputs_${System.nanoTime()}").apply { mkdirs() }
    }
    val verifier = remember(context) {
        ProofVerifier(tempRootDir = File(context.cacheDir, "verify_replay"))
    }
    val trustedStore = remember(context) {
        TrustedKeysStore(File(File(context.filesDir, AtelierMasterKey.PROVENANCE_DIR), "trusted_keys.json"))
    }

    var mainFile by remember { mutableStateOf<File?>(null) }
    var mainName by remember { mutableStateOf<String?>(null) }
    var companionFile by remember { mutableStateOf<File?>(null) }
    var companionName by remember { mutableStateOf<String?>(null) }
    var keyCardsJson by remember { mutableStateOf<List<String>>(emptyList()) }
    var keyCardName by remember { mutableStateOf<String?>(null) }
    var extraReceipts by remember { mutableStateOf<List<ByteArray>>(emptyList()) }
    var receiptName by remember { mutableStateOf<String?>(null) }
    var expectedRef by rememberSaveable { mutableStateOf("") }

    var isVerifying by remember { mutableStateOf(false) }
    var isReplaying by remember { mutableStateOf(false) }
    var report by remember { mutableStateOf<VerificationReport?>(null) }
    var hasReplayableJournal by remember { mutableStateOf(false) }
    var savedTrustedFeedback by remember { mutableStateOf(false) }

    val parsedQrFromInput = remember(expectedRef) { QrKeyPayloadCodec.parseOrNull(expectedRef) }

    DisposableEffect(Unit) {
        onDispose { workDir.deleteRecursively() }
    }

    fun runVerify(level2: Boolean) {
        val target = mainFile ?: return
        if (level2) isReplaying = true else isVerifying = true
        val comp = companionFile
        val cards = keyCardsJson
        val receipts = extraReceipts
        val ref = expectedRef.trim().ifBlank { null }
        scope.launch {
            val res = withContext(Dispatchers.IO) {
                verifier.verify(
                    artifactFile = target,
                    companionProofFile = comp,
                    trustedKeysStore = trustedStore,
                    expectedKeyReference = ref,
                    extraKeyCardsJson = cards,
                    extraReceipts = receipts,
                    runLevel2Replay = level2,
                )
            }
            report = res
            isVerifying = false
            isReplaying = false
        }
    }

    val mainPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val name = queryDisplayName(context, uri) ?: "artwork"
            val copied = withContext(Dispatchers.IO) { copyUriToTempFile(context, uri, File(workDir, "main_${sanitizeLeaf(name)}")) }
            if (copied != null) {
                mainFile = copied
                mainName = name
                hasReplayableJournal = withContext(Dispatchers.IO) {
                    zipContainsJournal(copied) || (companionFile?.let(::zipContainsJournal) == true)
                }
                savedTrustedFeedback = false
                runVerify(level2 = false)
            }
        }
    }

    val companionPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val name = queryDisplayName(context, uri) ?: "proof.esqproof"
            val copied = withContext(Dispatchers.IO) { copyUriToTempFile(context, uri, File(workDir, "comp_${sanitizeLeaf(name)}")) }
            if (copied != null) {
                companionFile = copied
                companionName = name
                hasReplayableJournal = withContext(Dispatchers.IO) {
                    zipContainsJournal(copied) || (mainFile?.let(::zipContainsJournal) == true)
                }
                if (mainFile != null) runVerify(level2 = false)
            }
        }
    }

    val keyCardPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val name = queryDisplayName(context, uri) ?: "artist.esqkey.json"
            val text = withContext(Dispatchers.IO) {
                readUriBytesBounded(context, uri, MAX_KEY_OR_RECEIPT_BYTES)?.toString(Charsets.UTF_8)
            }
            if (!text.isNullOrBlank()) {
                keyCardsJson = listOf(text)
                keyCardName = name
                if (mainFile != null) runVerify(level2 = false)
            }
        }
    }

    val receiptPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val name = queryDisplayName(context, uri) ?: "receipt.tsr"
            val bytes = withContext(Dispatchers.IO) {
                readUriBytesBounded(context, uri, MAX_KEY_OR_RECEIPT_BYTES)
            }
            if (bytes != null && bytes.isNotEmpty()) {
                extraReceipts = listOf(bytes)
                receiptName = name
                if (mainFile != null) runVerify(level2 = false)
            }
        }
    }

    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(usePlatformDefaultWidth = false),
    ) {
        val palette = rememberProofPalette()
        Surface(
            color = palette.container,
            shape = RoundedCornerShape(20.dp),
            modifier = Modifier
                .fillMaxWidth(0.94f)
                .widthIn(max = 680.dp)
                .padding(vertical = 20.dp)
                .border(1.dp, palette.outline, RoundedCornerShape(20.dp)),
        ) {
            Column(modifier = Modifier.padding(16.dp)) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = stringResource(R.string.prov_verify_title),
                        color = palette.ink,
                        fontSize = 18.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier
                            .weight(1f)
                            .semantics { heading() },
                    )
                    IconButton(onClick = onDismiss, modifier = Modifier.size(48.dp)) {
                        Icon(
                            imageVector = Icons.Default.Close,
                            contentDescription = stringResource(R.string.prov_identity_close),
                            tint = palette.ink,
                        )
                    }
                }
                HorizontalDivider(color = palette.divider, modifier = Modifier.padding(vertical = 8.dp))

                VerifyArtworkContent(
                    mainFileName = mainName,
                    companionFileName = companionName,
                    keyCardFileName = keyCardName,
                    receiptFileName = receiptName,
                    expectedRef = expectedRef,
                    onExpectedRefChange = {
                        expectedRef = it
                        savedTrustedFeedback = false
                    },
                    parsedQrFromInput = parsedQrFromInput,
                    savedTrustedFeedback = savedTrustedFeedback,
                    isVerifying = isVerifying,
                    isReplaying = isReplaying,
                    hasReplayableJournal = hasReplayableJournal,
                    report = report,
                    onPickMainFile = { mainPicker.launch(arrayOf("*/*")) },
                    onPickCompanionFile = { companionPicker.launch(arrayOf("*/*")) },
                    onPickKeyCardFile = { keyCardPicker.launch(arrayOf("*/*")) },
                    onPickReceiptFile = { receiptPicker.launch(arrayOf("*/*")) },
                    onSaveTrustedArtistFromQr = { qr ->
                        scope.launch {
                            withContext(Dispatchers.IO) {
                                trustedStore.upsertEntry(
                                    TrustedKeyEntry(
                                        shortId = qr.shortId,
                                        fingerprintSha256 = qr.fingerprintSha256,
                                        artistName = qr.artistName,
                                        publicKeySpkiB64 = "",
                                        addedUtc = AndroidKeystoreSigner.currentUtcIso(),
                                    ),
                                )
                            }
                            savedTrustedFeedback = true
                        }
                    },
                    onRunVerify = { runVerify(level2 = false) },
                    onRunLevel2Replay = { runVerify(level2 = true) },
                )
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun VerifyArtworkContent(
    mainFileName: String?,
    companionFileName: String?,
    keyCardFileName: String?,
    receiptFileName: String?,
    expectedRef: String,
    onExpectedRefChange: (String) -> Unit,
    parsedQrFromInput: QrKeyPayload?,
    savedTrustedFeedback: Boolean = false,
    isVerifying: Boolean = false,
    isReplaying: Boolean = false,
    hasReplayableJournal: Boolean = false,
    report: VerificationReport?,
    onPickMainFile: () -> Unit = {},
    onPickCompanionFile: () -> Unit = {},
    onPickKeyCardFile: () -> Unit = {},
    onPickReceiptFile: () -> Unit = {},
    onSaveTrustedArtistFromQr: (QrKeyPayload) -> Unit = {},
    onRunVerify: () -> Unit = {},
    onRunLevel2Replay: () -> Unit = {},
    modifier: Modifier = Modifier,
) {
    val palette = rememberProofPalette()
    val fieldColors = proofTextFieldColors(palette)
    val scroll = rememberScrollState()

    Column(
        verticalArrangement = Arrangement.spacedBy(10.dp),
        modifier = modifier
            .fillMaxWidth()
            .verticalScroll(scroll)
            .padding(top = 4.dp, bottom = 4.dp),
    ) {
        // Sélecteurs SAF
        Button(
            onClick = onPickMainFile,
            colors = ButtonDefaults.buttonColors(
                containerColor = palette.accent,
                contentColor = palette.onAccent,
            ),
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 48.dp),
        ) {
            Text(
                text = if (mainFileName != null) {
                    stringResource(R.string.prov_verify_main_selected_fmt, mainFileName)
                } else {
                    stringResource(R.string.prov_verify_pick_main)
                },
            )
        }

        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            OutlinedButton(onClick = onPickCompanionFile, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(
                    text = if (companionFileName != null) {
                        stringResource(R.string.prov_verify_companion_selected_fmt, companionFileName)
                    } else {
                        stringResource(R.string.prov_verify_pick_companion)
                    },
                    color = palette.ink,
                )
            }
            OutlinedButton(onClick = onPickKeyCardFile, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(
                    text = if (keyCardFileName != null) {
                        stringResource(R.string.prov_verify_keycard_selected_fmt, keyCardFileName)
                    } else {
                        stringResource(R.string.prov_verify_pick_keycard)
                    },
                    color = palette.ink,
                )
            }
            OutlinedButton(onClick = onPickReceiptFile, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(
                    text = if (receiptFileName != null) {
                        stringResource(R.string.prov_verify_receipt_selected_fmt, receiptFileName)
                    } else {
                        stringResource(R.string.prov_verify_pick_receipt)
                    },
                    color = palette.ink,
                )
            }
        }

        val expectedRefLabel = stringResource(R.string.prov_verify_expected_ref_label)
        Column(
            verticalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = expectedRefLabel,
                color = palette.muted,
                fontSize = 12.sp,
            )
            OutlinedTextField(
                value = expectedRef,
                onValueChange = onExpectedRefChange,
                singleLine = true,
                placeholder = { Text(stringResource(R.string.prov_verify_expected_ref_hint)) },
                colors = fieldColors,
                modifier = Modifier
                    .fillMaxWidth()
                    .semantics { contentDescription = expectedRefLabel },
            )
        }

        if (parsedQrFromInput != null) {
            Surface(
                color = palette.card,
                shape = RoundedCornerShape(12.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .border(1.dp, palette.accent, RoundedCornerShape(12.dp)),
            ) {
                Column(
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.padding(12.dp),
                ) {
                    Text(
                        text = stringResource(
                            R.string.prov_verify_qr_artist_fmt,
                            parsedQrFromInput.artistName.ifBlank { stringResource(R.string.prov_report_artist_unknown) },
                            parsedQrFromInput.shortId,
                        ),
                        color = palette.ink,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                    if (savedTrustedFeedback) {
                        StatusBanner(
                            icon = Icons.Default.Check,
                            text = stringResource(R.string.prov_verify_saved_trusted_artist),
                            tint = palette.success,
                            palette = palette,
                            isLiveRegion = true,
                        )
                    } else {
                        OutlinedButton(
                            onClick = { onSaveTrustedArtistFromQr(parsedQrFromInput) },
                            modifier = Modifier.heightIn(min = 48.dp),
                        ) {
                            Text(stringResource(R.string.prov_verify_save_trusted_artist), color = palette.ink)
                        }
                    }
                }
            }
        }

        if (mainFileName != null) {
            OutlinedButton(
                onClick = onRunVerify,
                enabled = !isVerifying && !isReplaying,
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
            ) {
                if (isVerifying) {
                    CircularProgressIndicator(color = palette.accent, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(8.dp))
                    Text(stringResource(R.string.prov_verify_running), color = palette.ink)
                } else {
                    Icon(Icons.Default.Refresh, contentDescription = null, tint = palette.ink, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(8.dp))
                    Text(stringResource(R.string.prov_verify_run_button), color = palette.ink)
                }
            }
        }

        if (report != null) {
            VerificationReportView(
                report = report,
                hasReplayableJournal = hasReplayableJournal,
                isReplaying = isReplaying,
                onRunLevel2Replay = onRunLevel2Replay,
                palette = palette,
            )
        }
    }
}

@Composable
private fun VerificationReportView(
    report: VerificationReport,
    hasReplayableJournal: Boolean,
    isReplaying: Boolean,
    onRunLevel2Replay: () -> Unit,
    palette: ProofPalette,
) {
    val (verdictIcon, verdictColor, verdictTitle) = verdictPresentation(report.verdict, palette)

    // Bandeau verdict icône + texte
    Surface(
        color = palette.card,
        shape = RoundedCornerShape(14.dp),
        modifier = Modifier
            .fillMaxWidth()
            .border(1.5.dp, verdictColor, RoundedCornerShape(14.dp))
            .semantics(mergeDescendants = true) { liveRegion = LiveRegionMode.Polite },
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.padding(14.dp),
        ) {
            Icon(
                imageVector = verdictIcon,
                contentDescription = null,
                tint = verdictColor,
                modifier = Modifier.size(24.dp),
            )
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = verdictTitle,
                    color = verdictColor,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.Bold,
                )
            }
        }
    }

    if (hasReplayableJournal) {
        Button(
            onClick = onRunLevel2Replay,
            enabled = !isReplaying,
            colors = ButtonDefaults.buttonColors(
                containerColor = palette.accent,
                contentColor = palette.onAccent,
            ),
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 48.dp),
        ) {
            if (isReplaying) {
                CircularProgressIndicator(color = palette.onAccent, modifier = Modifier.size(18.dp))
                Spacer(Modifier.width(8.dp))
                Text(stringResource(R.string.prov_verify_replay_running))
            } else {
                Text(stringResource(R.string.prov_verify_replay_button))
            }
        }
    }

    // Identité à 2 niveaux
    ReportCard(title = stringResource(R.string.prov_report_identity_heading), palette = palette) {
        val artistDisplay = report.artistName?.takeIf { it.isNotBlank() }
            ?: stringResource(R.string.prov_report_artist_unknown)
        KeyValueLine(stringResource(R.string.prov_report_artist_label), artistDisplay, palette)
        if (!report.masterShortId.isNullOrBlank()) {
            KeyValueLine(
                stringResource(R.string.prov_report_master_id_label),
                report.masterShortId,
                palette,
                mono = true,
            )
        }
        if (report.deviceShortId.isNotBlank()) {
            KeyValueLine(
                stringResource(R.string.prov_report_device_id_label),
                report.deviceShortId,
                palette,
                mono = true,
            )
        }
        KeyValueLine(
            stringResource(R.string.prov_report_backing_label),
            backingLabel(report.keyBacking),
            palette,
        )
    }

    val manifest = report.manifestSummary
    @Suppress("UNCHECKED_CAST")
    val stats = manifest?.get("session_stats") as? Map<String, Any?>
    @Suppress("UNCHECKED_CAST")
    val disclosures = manifest?.get("provenance_disclosures") as? Map<String, Any?>
    @Suppress("UNCHECKED_CAST")
    val inputIntegrity = stats?.get("input_integrity") as? Map<String, Any?>
    @Suppress("UNCHECKED_CAST")
    val kinematics = stats?.get("kinematics") as? Map<String, Any?>

    // Résumé de création
    ReportCard(title = stringResource(R.string.prov_report_creation_heading), palette = palette) {
        val genesisMode = (manifest?.get("genesis_mode") as? String).orEmpty()
        KeyValueLine(
            stringResource(R.string.prov_report_genesis_label),
            genesisModeLabel(genesisMode),
            palette,
        )
        val strokes = (stats?.get("stroke_count") as? Number)?.toInt() ?: 0
        val samples = (stats?.get("total_sample_count") as? Number)?.toInt() ?: 0
        val sessions = (stats?.get("session_count") as? Number)?.toInt() ?: 0
        val durationMs = (stats?.get("active_draw_duration_ms") as? Number)?.toLong() ?: 0L
        Text(
            text = listOf(
                pluralStringResource(R.plurals.prov_report_strokes_count, strokes, strokes),
                pluralStringResource(R.plurals.prov_report_samples_count, samples, samples),
                pluralStringResource(R.plurals.prov_report_sessions_count, sessions, sessions),
            ).joinToString(" • "),
            color = palette.ink,
            fontSize = 12.sp,
        )
        Text(
            text = stringResource(R.string.prov_report_duration_fmt, formatDurationMs(durationMs)),
            color = palette.muted,
            fontSize = 12.sp,
        )
        if (report.phashDistance != null && report.dhashDistance != null) {
            Text(
                text = stringResource(
                    R.string.prov_report_perceptual_dist_fmt,
                    report.phashDistance,
                    report.dhashDistance,
                ),
                color = palette.accent,
                fontSize = 12.sp,
            )
        }
    }

    // Mentions (disclosures)
    ReportCard(title = stringResource(R.string.prov_report_disclosures_heading), palette = palette) {
        val imports = (disclosures?.get("import_record_count") as? Number)?.toInt()
            ?: (disclosures?.get("import_record_seqs") as? List<*>)?.size ?: 0
        val selUndo = (disclosures?.get("selective_undo_count") as? Number)?.toInt() ?: 0
        val forkLayer = (disclosures?.get("fork_layer_count") as? Number)?.toInt() ?: 0
        val textRecs = (disclosures?.get("text_record_count") as? Number)?.toInt() ?: 0
        val items = buildList {
            if (imports > 0) add(pluralStringResource(R.plurals.prov_disclosure_imports, imports, imports))
            if (selUndo > 0) add(pluralStringResource(R.plurals.prov_disclosure_selective_undo, selUndo, selUndo))
            if (forkLayer > 0) add(pluralStringResource(R.plurals.prov_disclosure_fork_layer, forkLayer, forkLayer))
            if (textRecs > 0) add(pluralStringResource(R.plurals.prov_disclosure_text_records, textRecs, textRecs))
        }
        if (items.isEmpty()) {
            Text(
                text = stringResource(R.string.prov_report_disclosures_none),
                color = palette.muted,
                fontSize = 12.sp,
            )
        } else {
            items.forEach { item ->
                Text(text = "• $item", color = palette.ink, fontSize = 12.sp)
            }
        }
    }

    // Intégrité d'entrée OS
    if (inputIntegrity != null) {
        ReportCard(title = stringResource(R.string.prov_report_input_heading), palette = palette) {
            val verified = (inputIntegrity["os_verified_event_count"] as? Number)?.toInt() ?: 0
            val a11y = (inputIntegrity["accessibility_generated_count"] as? Number)?.toInt() ?: 0
            val obscured = (inputIntegrity["obscured_window_count"] as? Number)?.toInt() ?: 0
            Text(
                text = stringResource(R.string.prov_report_input_verified_fmt, verified, a11y, obscured),
                color = palette.ink,
                fontSize = 12.sp,
            )
            Text(
                text = stringResource(R.string.prov_report_input_neutral_note),
                color = palette.muted,
                fontSize = 11.sp,
            )
        }
    }

    // Cinématique agrégée
    if (kinematics != null) {
        ReportCard(title = stringResource(R.string.prov_report_kinematics_heading), palette = palette) {
            val pressureMean = (kinematics["pressure_mean_milli"] as? Number)?.toInt() ?: 0
            val speedMean = (kinematics["speed_mean_px_s"] as? Number)?.toInt() ?: 0
            val pauseP50 = (kinematics["pause_p50_ms"] as? Number)?.toInt() ?: 0
            val cancelBps = (kinematics["cancelled_rate_bps"] as? Number)?.toInt() ?: 0
            Text(
                text = stringResource(
                    R.string.prov_report_kinematics_fmt,
                    pressureMean,
                    speedMean,
                    pauseP50,
                    cancelBps,
                ),
                color = palette.ink,
                fontSize = 12.sp,
            )
        }
    }

    // Reçus externes .tsr / .ots
    ReportCard(title = stringResource(R.string.prov_report_receipts_heading), palette = palette) {
        if (report.timestampReceipts.isEmpty()) {
            Text(
                text = stringResource(R.string.prov_report_receipts_none),
                color = palette.muted,
                fontSize = 12.sp,
            )
        } else {
            report.timestampReceipts.forEach { ts ->
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Icon(
                        imageVector = if (ts.valid) Icons.Default.Check else Icons.Default.Warning,
                        contentDescription = null,
                        tint = if (ts.valid) palette.success else palette.danger,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = if (ts.valid) {
                            stringResource(
                                R.string.prov_report_receipt_valid_fmt,
                                ts.kind.uppercase(Locale.ROOT),
                                ts.genTimeUtc.ifBlank { "-" },
                            )
                        } else {
                            stringResource(
                                R.string.prov_report_receipt_invalid_fmt,
                                ts.kind.uppercase(Locale.ROOT),
                                stringResource(R.string.prov_verdict_invalid_receipt),
                            )
                        },
                        color = palette.ink,
                        fontSize = 12.sp,
                    )
                }
            }
        }
    }

    // Limites sobres
    ReportCard(title = stringResource(R.string.prov_report_limits_heading), palette = palette) {
        Text(
            text = stringResource(R.string.prov_report_limits_body),
            color = palette.muted,
            fontSize = 12.sp,
        )
    }
}

@Composable
private fun ReportCard(
    title: String,
    palette: ProofPalette,
    content: @Composable () -> Unit,
) {
    Surface(
        color = palette.card,
        shape = RoundedCornerShape(12.dp),
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, palette.outline, RoundedCornerShape(12.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.padding(12.dp),
        ) {
            Text(
                text = title,
                color = palette.ink,
                fontSize = 13.sp,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.semantics { heading() },
            )
            content()
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun KeyValueLine(
    label: String,
    value: String,
    palette: ProofPalette,
    mono: Boolean = false,
) {
    FlowRow(
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalArrangement = Arrangement.spacedBy(2.dp),
        modifier = Modifier
            .fillMaxWidth()
            .semantics(mergeDescendants = true) {},
    ) {
        Text(text = label, color = palette.muted, fontSize = 12.sp, modifier = Modifier.padding(end = 8.dp))
        Text(
            text = value,
            color = palette.ink,
            fontSize = 12.sp,
            fontFamily = if (mono) FontFamily.Monospace else FontFamily.Default,
            fontWeight = FontWeight.Medium,
        )
    }
}

@Composable
private fun StatusBanner(
    icon: ImageVector,
    text: String,
    tint: Color,
    palette: ProofPalette,
    isLiveRegion: Boolean = false,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(10.dp))
            .background(palette.surface)
            .border(1.dp, tint, RoundedCornerShape(10.dp))
            .then(if (isLiveRegion) Modifier.semantics { liveRegion = LiveRegionMode.Polite } else Modifier)
            .padding(10.dp),
    ) {
        Icon(imageVector = icon, contentDescription = null, tint = tint, modifier = Modifier.size(18.dp))
        Text(text = text, color = palette.ink, fontSize = 12.sp, modifier = Modifier.weight(1f))
    }
}

@Composable
private fun verdictPresentation(
    verdict: ProvenanceVerdict,
    palette: ProofPalette,
): Triple<ImageVector, Color, String> = when (verdict) {
    ProvenanceVerdict.VERIFIED_FULL ->
        Triple(Icons.Default.Check, palette.success, stringResource(R.string.prov_verdict_verified_full))
    ProvenanceVerdict.VERIFIED_REPLAY_ROUNDING_TOLERANCE ->
        Triple(Icons.Default.Check, palette.success, stringResource(R.string.prov_verdict_verified_tolerance))
    ProvenanceVerdict.VERIFIED_EXACT ->
        Triple(Icons.Default.Check, palette.success, stringResource(R.string.prov_verdict_verified_exact))
    ProvenanceVerdict.VERIFIED_PERCEPTUAL_COPY ->
        Triple(Icons.Default.Info, palette.accent, stringResource(R.string.prov_verdict_perceptual_copy))
    ProvenanceVerdict.VERIFIED_UNTRUSTED_KEY ->
        Triple(Icons.Default.Info, palette.accent, stringResource(R.string.prov_verdict_untrusted_key))
    ProvenanceVerdict.KEY_REVOKED ->
        Triple(Icons.Default.Warning, palette.danger, stringResource(R.string.prov_verdict_key_revoked))
    ProvenanceVerdict.INVALID_SIGNATURE ->
        Triple(Icons.Default.Warning, palette.danger, stringResource(R.string.prov_verdict_invalid_signature))
    ProvenanceVerdict.INVALID_RECEIPT ->
        Triple(Icons.Default.Warning, palette.danger, stringResource(R.string.prov_verdict_invalid_receipt))
    ProvenanceVerdict.TAMPERED_CONTENT ->
        Triple(Icons.Default.Warning, palette.danger, stringResource(R.string.prov_verdict_tampered_content))
    ProvenanceVerdict.INVALID_FORMAT ->
        Triple(Icons.Default.Warning, palette.danger, stringResource(R.string.prov_verdict_invalid_format))
    ProvenanceVerdict.NO_PROOF_FOUND ->
        Triple(Icons.Default.Info, palette.muted, stringResource(R.string.prov_verdict_no_proof_found))
}

@Composable
private fun backingLabel(backing: ProvenanceKeyBacking): String = when (backing) {
    ProvenanceKeyBacking.STRONGBOX -> stringResource(R.string.prov_backing_strongbox)
    ProvenanceKeyBacking.TEE -> stringResource(R.string.prov_backing_tee)
    ProvenanceKeyBacking.SECURE_ENCLAVE -> stringResource(R.string.prov_backing_secure_enclave)
    ProvenanceKeyBacking.SOFTWARE -> stringResource(R.string.prov_backing_software)
    ProvenanceKeyBacking.UNKNOWN -> stringResource(R.string.prov_backing_unknown)
}

@Composable
private fun genesisModeLabel(mode: String): String = when (mode) {
    "blank" -> stringResource(R.string.prov_genesis_blank)
    "imported_ora" -> stringResource(R.string.prov_genesis_imported_ora)
    "imported_psd" -> stringResource(R.string.prov_genesis_imported_psd)
    "forked_variant" -> stringResource(R.string.prov_genesis_forked_variant)
    else -> stringResource(R.string.prov_genesis_unknown)
}

private fun formatDurationMs(durationMs: Long): String {
    val totalSec = (durationMs / 1000L).coerceAtLeast(0L)
    val h = totalSec / 3600L
    val m = (totalSec % 3600L) / 60L
    val s = totalSec % 60L
    return when {
        h > 0 -> "${h}h ${m}m ${s}s"
        m > 0 -> "${m}m ${s}s"
        else -> "${s}s"
    }
}

private fun pickTwoWordIndices(): Pair<Int, Int> {
    val rng = SecureRandom()
    val a = rng.nextInt(Bip39Mnemonic.WORD_COUNT_12)
    var b = rng.nextInt(Bip39Mnemonic.WORD_COUNT_12)
    while (b == a) {
        b = rng.nextInt(Bip39Mnemonic.WORD_COUNT_12)
    }
    return minOf(a, b) to maxOf(a, b)
}

private fun queryDisplayName(context: Context, uri: Uri): String? =
    runCatching {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { if (it.moveToFirst()) it.getString(0) else null }
    }.getOrNull()

private fun sanitizeLeaf(raw: String): String =
    raw.trim().replace(Regex("[^A-Za-z0-9._-]"), "_").ifBlank { "file" }

private const val MAX_KEY_OR_RECEIPT_BYTES = 1024 * 1024
private const val MAX_IMPORT_COPY_BYTES = 128L * 1024L * 1024L

private fun readUriBytesBounded(context: Context, uri: Uri, maxBytes: Int): ByteArray? =
    runCatching {
        context.contentResolver.openInputStream(uri)?.use { input ->
            val out = java.io.ByteArrayOutputStream()
            val buf = ByteArray(16 * 1024)
            var total = 0
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                total += n
                if (total > maxBytes) return null
                out.write(buf, 0, n)
            }
            out.toByteArray()
        }
    }.getOrNull()

private fun copyUriToTempFile(context: Context, uri: Uri, dest: File): File? =
    runCatching {
        dest.parentFile?.mkdirs()
        context.contentResolver.openInputStream(uri)?.use { input ->
            dest.outputStream().buffered().use { output ->
                val buf = ByteArray(16 * 1024)
                var total = 0L
                while (true) {
                    val n = input.read(buf)
                    if (n < 0) break
                    total += n
                    if (total > MAX_IMPORT_COPY_BYTES) {
                        dest.delete()
                        return null
                    }
                    output.write(buf, 0, n)
                }
            }
        } ?: return null
        dest
    }.getOrNull()

private fun zipContainsJournal(file: File): Boolean =
    runCatching {
        val head = file.inputStream().use { input ->
            val buf = ByteArray(4)
            if (input.read(buf) < 4) return false
            buf
        }
        if (head[0] != 0x50.toByte() || head[1] != 0x4b.toByte()) return false
        ZipInputStream(file.inputStream().buffered()).use { zis ->
            while (true) {
                val entry = zis.nextEntry ?: break
                if (entry.name == "journal.bin") return@use true
            }
            false
        }
    }.getOrDefault(false)
