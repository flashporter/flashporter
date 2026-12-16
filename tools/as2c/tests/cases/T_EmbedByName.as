package
{
	import flash.display.Bitmap;

	// An [Embed] field and a Class field reached by a name made at run time are Class values. The field table gave
	// the embed's path as a String, so `this[name] as Class` was null (Kingdom's PlayState: its two backdrops, then
	// #1009 every frame) and `is Class` false; a Class variable came back as an opaque pointer.
	public class T_EmbedByName
	{
		[Embed(source = "pics/box.png")] private var BoxImg:Class;
		public var kind:Class = Animal;
		public var none:Class = null;

		public static function run():void
		{
			new T_EmbedByName().test("Box");
		}

		private function test(name:String):void
		{
			var c:Class = this[name + "Img"] as Class;
			trace(c != null, this[name + "Img"] is Class, c == BoxImg);
			var b:Bitmap = new c();
			trace(b.bitmapData.width > 0);
			var f:String = "kind";
			var k:Class = this[f] as Class;
			trace(k == Animal, this[f] is Class, (new k()).speak());
			this[f] = BoxImg;
			trace(kind == BoxImg, (this[f] as Class) == BoxImg);
			f = "none";
			trace(this[f] == null, (this[f] as Class) == null);
			this[f] = Animal;
			trace(none == Animal);
			// a text is not a class
			var s:* = "pics/box.png";
			trace((s as Class) == null, s is Class);
		}
	}
}
