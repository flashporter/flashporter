package
{
	// x.b.c = v when x has no <b> (ECMA-357 ResolveValue): the <b/> is made, then c is set in it. The write
	// was lost. With a <b> already there, the first one is written to, as before.
	public class T_XmlNestedSet
	{
		public static function run():void
		{
			var z:XML = <a/>;
			z.b.c = "deep";
			trace(z.toXMLString().replace(/\s/g, ""));
			z.b.d = 2;
			trace(z.b.length(), z.b.d, z.b.c);
			var w:XML = <a/>;
			w.item.@id = 5;
			trace(w.toXMLString().replace(/\s/g, ""));
			var y:XML = <a><b n="1"/><b n="2"/></a>;
			y.b.c = "x";
			trace(y.b[0].c, y.b[1].c.length());
		}
	}
}
