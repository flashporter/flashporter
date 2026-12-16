package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08):
	// toString() on a value typed XMLList took the Array method branch (toString is an Array method too), so it
	// gave List_toString: the items joined with commas. Flash: the text of a list of one simple element, else
	// toXMLString(), the elements one per line.
	public class T_XmlListToString
	{
		public static function run():void
		{
			var x:XML = <a><b id="1"/><b id="2"/><c>hi</c></a>;
			var bs:XMLList = x.b;
			trace(bs.toString());
			trace(x.c.toString(), x.c.toString().length);
			var none:XMLList = x.d;
			trace("[" + none.toString() + "]");
			trace(bs.toString() == bs.toXMLString());
			var nothing:XMLList = null;
			try { trace(nothing.toString()); } catch (e:TypeError) { trace("TypeError", e.errorID); }
		}
	}
}
