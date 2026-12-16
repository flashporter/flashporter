package {
	/** a DOCTYPE with an internal subset is skipped whole, as Flash does (XML_AUDIT X-09) */
	public class T_XmlDoctypeSubset {
		public static function run():void {
			var x:XML = new XML("<!DOCTYPE t [<!ENTITY e 'v'>]><t>ok</t>");
			trace(x.name(), x.text());
			// a '>' or ']' in a quoted value or a comment of the subset does not end it
			var y:XML = new XML("<?xml version='1.0'?><!DOCTYPE r [\n" +
				"  <!ENTITY a \"]>\">\n  <!-- ]> -->\n  <!ATTLIST r k CDATA '>'>\n]>\n<r k='1'><s/></r>");
			trace(y.name(), y.@k, y.s.length());
			// a plain DOCTYPE and one with an external id still work
			trace(new XML("<!DOCTYPE p SYSTEM 'p.dtd'><p>a</p>").text());
			trace(new XML("<!DOCTYPE q><q>b</q>").text());
			// a processing instruction in the subset: a quote in it opens nothing, a ']>' ends nothing
			trace(new XML("<!DOCTYPE u [<?pi it's ]> here?>]><u>c</u>").text());
		}
	}
}
