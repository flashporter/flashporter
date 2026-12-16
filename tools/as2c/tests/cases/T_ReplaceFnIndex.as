package
{
	// String.replace(String, Function) (audit CODE_REVIEW_AS3_2026-12-08 L1): the function gets the match's index
	// in characters (UTF-16 units), as indexOf gives it. It got the byte offset, so text with accents or other
	// letters outside ASCII gave a larger index.
	public class T_ReplaceFnIndex
	{
		public static function run():void
		{
			var at:Array = [];
			var f:Function = function(m:String, i:int, s:String):String { at.push(i); return "[" + m + "]"; };
			trace("éa".replace("a", f), "éa".indexOf("a"));
			trace("çğışöü-x".replace("x", f), "çğışöü-x".indexOf("x"));
			trace("abc".replace("c", f));
			trace("日本語テキスト".replace("テ", f), "日本語テキスト".indexOf("テ"));
			trace(at);
		}
	}
}
