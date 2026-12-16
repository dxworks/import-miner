@file:JvmName("Main")
package a.b

import java.util.UUID
import kotlin.collections.*
import org.acme.Long as Short
import org.acme.`in`.Keyword
import org.acme.extension // why
// import not.an.Import
/* import not.an.Import */

fun main() { println("import not.an.Import"); val s = """
import not.an.Import
""" }
