# kotlinx.serialization keeps what it needs through its own rules; these
# cover the app's saved data classes.
-keepclassmembers @kotlinx.serialization.Serializable class io.github.priyanshu643.sandesh.** {
    *** Companion;
    kotlinx.serialization.KSerializer serializer(...);
}
-keepattributes *Annotation*, InnerClasses
