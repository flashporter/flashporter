// 2026-12-11: an embedded file whose name has letters outside ASCII could not be opened by the program on
// Windows (the path is UTF-8, fopen reads it in the ANSI code page): "missing embedded image". Naya's
// Quest's SWF names two of its fonts with a section sign (FFDec's mark for such a name), so every text of
// the game was drawn as solid blocks.
package {
	import flash.display.Bitmap;
	import flash.display.BitmapData;
	import flash.utils.ByteArray;

	public class T_EmbedName {
		[Embed(source = "pics/box.png")] private static var Plain:Class;
		[Embed(source = "pics/§1_ small box§.png")] private static var Marked:Class;
		[Embed(source = "pics/§words§.csv", mimeType = "application/octet-stream")] private static var Words:Class;
		[Embed(source = "pics/words.csv", mimeType = "application/octet-stream")] private static var PlainWords:Class;

		public static function run():void {
			var plain:BitmapData = (new Plain() as Bitmap).bitmapData;
			var marked:BitmapData = (new Marked() as Bitmap).bitmapData;
			trace(marked.width == plain.width, marked.height == plain.height, marked.width > 0);
			var words:ByteArray = new Words();
			var plainWords:ByteArray = new PlainWords();
			trace(words.length == plainWords.length, words.length > 0);
		}
	}
}
