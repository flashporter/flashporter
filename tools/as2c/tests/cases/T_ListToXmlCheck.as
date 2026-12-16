package
{
	import flash.geom.Point;

	// An Array given where XML is wanted (audit CODE_REVIEW_AS3_2026-12-08 M2): its first item was used as XML
	// whatever it was, so an Object's or a Point's fields were read as an XML's. Only an XML item is XML; anything
	// else is not XML here, as for a single value that is not XML (any_to_xml).
	public class T_ListToXmlCheck
	{
		public static function run():void
		{
			var o:* = [{a: 1, b: "text"}];
			var x:XML = o;
			trace(x == null);
			var p:* = [new Point(1, 2)];
			var y:XML = p;
			trace(y == null);
			var good:* = [new XML("<a>1</a>")];
			var z:XML = good;
			trace(z.toXMLString());
			var empty:* = [];
			var e:XML = empty;
			trace(e == null);
		}
	}
}
