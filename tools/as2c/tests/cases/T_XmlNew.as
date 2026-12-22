package
{
	// new XML(x): an XML argument is copied (Flash), not turned into its text. as2c parsed String(x): an
	// element without children gives "" there, so Snailiad's `new XML(<vars/>)` lost its name, its save data's
	// <vars> was never found, and the snail came back at (0, 0) after dying, again and again (2026-11-23).
	public class T_XmlNew
	{
		public static function run():void
		{
			var a:XML = new XML(<vars/>);
			trace(a.name(), a.toXMLString());
			a.appendChild(<savex>120</savex>);
			trace(int(a.savex), a.toXMLString());
			var b:XML = new XML(a);
			b.savex = 7;
			trace(int(a.savex), int(b.savex));
			var save:XML = <save><vars><savex>40</savex><savey>56</savey></vars></save>;
			var list:XMLList = save.vars;
			var c:XML = new XML(list);
			trace(c.name(), int(c.savex), int(c.savey));
			var d:XML = new XML("<k a=\"1\">t</k>");
			trace(d.name(), d.@a, d.toString());
			var any:* = <w><z>3</z></w>;
			var e:XML = new XML(any);
			trace(e.name(), int(e.z));
			var f:XML = new XML(<empty/>);
			f.appendChild(<x>1</x>);
			save.appendChild(f);
			trace(save.empty.length(), int(save.empty.x));
			// 2026-12-22: XML(bytes) reads the bytes' text (Demons vs Fairyland's GameSettings: XML(new Xml_divers()),
			// an embedded file); it was null
			var bytes:flash.utils.ByteArray = new flash.utils.ByteArray();
			bytes.writeUTFBytes("<s><gold>12</gold></s>");
			var g:XML = XML(bytes);
			trace(g.name(), int(g.gold));
			var o:Object = bytes;
			trace(int(XML(o).gold), XML(o) === XML(o), XML(c) === c);
		}
	}
}
