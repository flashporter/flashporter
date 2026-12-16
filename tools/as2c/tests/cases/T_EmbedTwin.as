// 2026-12-16: an [Embed] static field with an instance member of the same name (C name T_EmbedTwin_Img_static)
// was named T_EmbedTwin_Img in the name table of reflect.c, so the C did not compile. Found by reading the
// translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08, reflect.py:104).
package {
	import flash.display.Bitmap;

	public class T_EmbedTwin {
		[Embed(source = "pics/box.png")] public static var Img:Class;
		public var Img:int = 3;

		public static function run():void {
			var box:Bitmap = new T_EmbedTwin.Img() as Bitmap;
			trace(box.bitmapData.width > 0, new T_EmbedTwin().Img);
			var name:String = "Img";
			trace(T_EmbedTwin[name] != null);
		}
	}
}
