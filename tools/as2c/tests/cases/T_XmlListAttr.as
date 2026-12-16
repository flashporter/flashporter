package {
	/** the attributes of an XMLList of several elements: every element's (PR #92, #123) */
	public class T_XmlListAttr {
		public static function run():void {
			var x:XML = <r><item id="1"/><item id="2"/><other/></r>;
			trace(x.item.@id.length());
			trace(x.item.@id.toString());
			var list:* = x.item;
			trace(list["@id"].toString(), list["@id"].length());
			// as an XMLList, in a for each, and with @*
			var ids:XMLList = x.item.@id;
			trace(ids.length(), ids[1], ids[0].parent() == x.item[0]);
			var all:String = "";
			for each (var a:XML in x.item.@id) {
				all += a + ";";
			}
			trace(all, x.item.@*.length());
			// one element: as before; none: empty
			trace(x.other.@id.length(), x.item.(@id == "2").@id.toString(), x.nothing.@id.toString() == "");
			// a name known at run time
			var n:String = "id";
			trace(x.item.@[n].length(), x.item.@[n].toString());
			// compared as text
			trace(x.item.@id == "12");
		}
	}
}
