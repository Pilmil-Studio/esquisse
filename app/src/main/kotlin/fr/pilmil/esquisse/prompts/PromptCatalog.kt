package fr.pilmil.esquisse.prompts

import kotlin.random.Random

/**
 * Tirage aléatoire d'amorces créatives garantissant l'absence de répétition immédiate
 * (lorsque le catalogue contient au moins 2 consignes).
 */
class PromptRoller<T>(
    private val items: List<T>,
    private val random: Random = Random.Default,
) {
    private var lastIndex: Int = -1

    init {
        require(items.isNotEmpty()) { "Le catalogue d'amorces ne peut pas être vide" }
    }

    fun next(): T {
        if (items.size == 1) {
            lastIndex = 0
            return items[0]
        }
        var candidate = random.nextInt(items.size)
        if (candidate == lastIndex) {
            candidate = (candidate + 1 + random.nextInt(items.size - 1)) % items.size
        }
        lastIndex = candidate
        return items[candidate]
    }
}

data class PromptEntry(
    val fr: String,
    val en: String,
)

/**
 * Catalogue local d'amorces de dessin (32 consignes bilingues FR / EN), sans score ni réseau.
 */
object PromptCatalog {
    val entries: List<PromptEntry> = listOf(
        PromptEntry(
            fr = "Dessiner un objet de la table en une seule ligne continue.",
            en = "Draw an object on the table in a single continuous line.",
        ),
        PromptEntry(
            fr = "Croquer ta main non dominante sans regarder ta feuille.",
            en = "Sketch your non-dominant hand without looking at your sheet.",
        ),
        PromptEntry(
            fr = "Capturer la lumière d'une fenêtre uniquement avec des ombres.",
            en = "Capture light from a window using only shadows.",
        ),
        PromptEntry(
            fr = "Inventer une plante imaginaire à partir de 3 formes géométriques.",
            en = "Invent an imaginary plant built from 3 geometric shapes.",
        ),
        PromptEntry(
            fr = "Dessiner une tasse ou un verre vu de très haut.",
            en = "Draw a mug or glass seen from directly above.",
        ),
        PromptEntry(
            fr = "Composer un paysage calme avec seulement 3 valeurs de gris.",
            en = "Compose a calm landscape using only 3 values of gray.",
        ),
        PromptEntry(
            fr = "Transformer une tache aléatoire en animal ou créature.",
            en = "Turn a random blot into an animal or creature.",
        ),
        PromptEntry(
            fr = "Dessiner un bâtiment de mémoire en exagérant sa hauteur.",
            en = "Draw a building from memory while exaggerating its height.",
        ),
        PromptEntry(
            fr = "Esquisser des chaussures posées dans l'entrée.",
            en = "Sketch a pair of shoes resting by the doorway.",
        ),
        PromptEntry(
            fr = "Remplir la page avec 5 expressions de visage simples.",
            en = "Fill the page with 5 simple facial expressions.",
        ),
        PromptEntry(
            fr = "Dessiner un vélo ou un outil mécanique uniquement en contours.",
            en = "Draw a bicycle or mechanical tool using contours only.",
        ),
        PromptEntry(
            fr = "Imaginer la façade d'une petite boutique de quartier.",
            en = "Imagine the storefront of a small neighborhood shop.",
        ),
        PromptEntry(
            fr = "Étudier les plis d'un tissu ou d'un vêtement froissé.",
            en = "Study the folds of a crumpled cloth or garment.",
        ),
        PromptEntry(
            fr = "Dessiner un arbre en hiver en insistant sur les branches.",
            en = "Draw a winter tree focusing on the branching structure.",
        ),
        PromptEntry(
            fr = "Créer une série de 4 nuages aux silhouettes différentes.",
            en = "Create a series of 4 clouds with distinct silhouettes.",
        ),
        PromptEntry(
            fr = "Dessiner un coin de pièce en perspective intuitive.",
            en = "Draw a corner of a room in intuitive perspective.",
        ),
        PromptEntry(
            fr = "Croquer un fruit coupé en deux avec ses pépins ou son noyau.",
            en = "Sketch a fruit cut in half showing its seeds or pit.",
        ),
        PromptEntry(
            fr = "Inventer une carte postale d'un lieu où tu aimerais marcher.",
            en = "Design a postcard of a place where you would like to walk.",
        ),
        PromptEntry(
            fr = "Dessiner un oiseau au repos avec le moins de traits possible.",
            en = "Draw a resting bird with as few strokes as possible.",
        ),
        PromptEntry(
            fr = "Explorer les textures : écorce, pierre, eau calme et feuillage.",
            en = "Explore four textures: bark, stone, still water, and foliage.",
        ),
        PromptEntry(
            fr = "Dessiner un objet métallique en cherchant ses reflets clairs.",
            en = "Draw a metallic object by looking for its bright highlights.",
        ),
        PromptEntry(
            fr = "Composer une nature morte avec 3 objets de tailles contrastées.",
            en = "Compose a still life with 3 objects of contrasting sizes.",
        ),
        PromptEntry(
            fr = "Dessiner une silhouette en mouvement en 10 traits rapides.",
            en = "Draw a figure in motion in 10 quick strokes.",
        ),
        PromptEntry(
            fr = "Représenter un livre ouvert et les ombres de ses pages.",
            en = "Depict an open book and the shadows between its pages.",
        ),
        PromptEntry(
            fr = "Dessiner une clé ou un trousseau avec un cadrage très serré.",
            en = "Draw a key or keyring with a very tight crop.",
        ),
        PromptEntry(
            fr = "Créer un motif répétitif inspiré de feuilles ou de vagues.",
            en = "Create a repeating pattern inspired by leaves or waves.",
        ),
        PromptEntry(
            fr = "Dessiner ce que tu vois par la fenêtre en format panoramique.",
            en = "Draw what you see out the window in a wide panoramic frame.",
        ),
        PromptEntry(
            fr = "Esquisser une lampe allumée et le halo qu'elle projette.",
            en = "Sketch a lit lamp and the soft glow it casts.",
        ),
        PromptEntry(
            fr = "Dessiner un insecte vu à la loupe avec un crayon fin.",
            en = "Draw an insect as seen under a magnifying glass with a fine line.",
        ),
        PromptEntry(
            fr = "Imaginer un pont modeste au-dessus d'un ruisseau.",
            en = "Imagine a modest footbridge over a stream.",
        ),
        PromptEntry(
            fr = "Dessiner uniquement les espaces vides autour d'une chaise.",
            en = "Draw only the negative spaces around a chair.",
        ),
        PromptEntry(
            fr = "Faire un autoportrait rapide à partir d'un reflet flou.",
            en = "Make a quick self-portrait from a soft reflection.",
        ),
    )

    fun forLanguage(languageTag: String): List<String> {
        val useEnglish = languageTag.startsWith("en", ignoreCase = true)
        return entries.map { if (useEnglish) it.en else it.fr }
    }
}
