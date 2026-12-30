package {
	/** a literal with spaces behind `<` and `</` and round `=` (Anodyne's fake_xml): the Flash compiler reads it like one without */
	public class T_XmlLiteralSpace {
		public static function run():void {
			var x:XML = < Root x = "0" y = "a < b" p = "" /> ;
			x.setName("other");
			x.@p = "2";
			trace(x.name(), x.@x, x.@y, x.@p);
			var n:String = "v";
			var y:XML = < a >< b c = {n} > {n} </ b ><![CDATA[< d >]]></ a >;
			trace(y.b.@c, y.b.toString().length > 0, y.text().toString());
			var i:int = 3, m:int = 5;
			trace(i < m, (i) < m && m > i);
			var v:Vector.< int > = new Vector.< int >();
			v.push(4);
			trace(v.length < m, v[0]);
		}
	}
}
