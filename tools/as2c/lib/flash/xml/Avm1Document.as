// flash.xml.Avm1Document: the document of an ActionScript 2 XML (as3/avm1_xml.inc): a text that is no XML is told by `status`, and what was
// read before the mistake stays. No name of Flash's.
package flash.xml
{
	public class Avm1Document extends XMLDocument
	{
		public var status:int = 0;
		public var owner:Object = null; // the movie's own XML object

		public function read(source:String, white:Boolean):void
		{
			ignoreWhite = white;
			status = 0;
			try {
				parseXML(source);
			} catch (e:Error) {
				// ADAPTATION: an end-tag without its start (-10 in Flash) is -9 too
				status = e.errorID == 1091 ? -2 : e.errorID == 1092 ? -3 : e.errorID == 1093 ? -4 : e.errorID == 1094 ? -5 : e.errorID == 1095 ? -8 :
					e.errorID == 1085 ? -9 : -6;
			}
		}

		override public function cloneNode(deep:Boolean):XMLNode
		{
			var copy:Avm1Document = new Avm1Document();
			copy.xmlDecl = xmlDecl;
			copy.docTypeDecl = docTypeDecl;
			for (var i:int = 0; deep && i < childNodes.length; i++)
				copy.appendChild((childNodes[i] as XMLNode).cloneNode(true));
			return copy;
		}
	}
}
