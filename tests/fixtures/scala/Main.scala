package a.b

import java.util.List
import java.util.{Map, Set => JSet, HashMap => _, _}
import scala.collection.mutable._, scala.util.Try
import cats.syntax.all.*
import org.acme.{
  First,
  Second // why
}
import cats.given
import org.acme.Old as New
// import not.an.Import

object Main {
  import org.acme.Nested
  def f() = { import org.acme.inner.Deep; 1 }
  val s = "import not.an.Import"
}
export org.acme.Shared
