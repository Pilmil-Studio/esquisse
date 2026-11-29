# Classe JNI : les symboles natifs (Java_fr_pilmil_esquisse_engine_EsquisseEngine_*) sont résolus par nom,
# donc ni la classe ni ses méthodes natives ne doivent être renommées ou retirées.
# Le code natif n'appelle aucune méthode Java et ne lit aucun champ (pas de FindClass, GetMethodID, GetFieldID
# ni RegisterNatives dans esquisse_jni.cpp) : aucune autre règle -keep n'est nécessaire côté JNI.
-keep class fr.pilmil.esquisse.engine.EsquisseEngine {
    native <methods>;
}
-keepclasseswithmembernames class * {
    native <methods>;
}

# Traces d'erreur lisibles avec le fichier de correspondance (mapping.txt) sans exposer les noms de fichiers sources.
-keepattributes SourceFile,LineNumberTable
-renamesourcefileattribute SourceFile
