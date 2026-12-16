// 2026-12-16: null and missing arguments in three library classes (audit NK3, NK7, NK8).
// NK3: TextField.defaultTextFormat = null / setTextFormat(null) stopped with #1009 inside TextFormat.mergeFrom;
// Flash throws TypeError #2007. NK7: new QName("u", undefined) lost the URI and became the name "u".
// NK8: a SharedObject made with `new` (not getLocal) has no file: flush, clear and close write none.
package
{
	import flash.net.SharedObject;
	import flash.text.TextField;

	public class T_LibNullArgs
	{
		public static function run():void
		{
			var t:TextField = new TextField();
			try {
				t.defaultTextFormat = null;
				trace("no error");
			} catch (e:TypeError) {
				trace("default", e.errorID);
			}
			try {
				t.setTextFormat(null);
				trace("no error");
			} catch (e2:TypeError) {
				trace("set", e2.errorID);
			}

			var q:QName = new QName("u", undefined);
			trace(q.uri, q.localName == "", q.toString());
			q = new QName(undefined, "x");
			trace(q.uri == "", q.localName, q.toString());
			q = new QName(null, "y");
			trace(q.uri == null, q.toString());
			q = new QName("z");
			trace(q.uri == "", q.localName);
			// avmplus QNameObject(factory, nameatom): a null name is the String "null", "*" is any name in any
			// namespace, and an undefined URI with a QName name keeps that QName's URI
			q = new QName(null);
			trace(q.localName, q.uri == "");
			q = new QName("*");
			trace(q.uri == null, q.toString());
			q = new QName(undefined, new QName("ns", "w"));
			trace(q.uri, q.toString());

			var so:SharedObject = new SharedObject();
			so.data.n = 1;
			trace(so.flush());
			so.clear();
			so.close();
			trace(so.data.n);
		}
	}
}
