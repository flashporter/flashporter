// 2026-12-16: `use namespace ns` with no `;` (ASI ends it at the line's end) was skipped up to the next `;`:
// the class header and the code before the first `;` went with it, and as2c then looped for ever on the `}`
// that was left. In a class body it took the next member. Found by reading the translator (no game showed it
// yet; audit CODE_REVIEW_TOOLS_B 2026-12-08, parse.py:332-336 and 434-445).
package {
	import flash.utils.flash_proxy;
	use namespace flash_proxy

	public class T_UseNoSemicolon {
		use namespace flash_proxy
		public static var count:int = 2;

		public static function run():void {
			trace("first", count);
			count++;
			trace("second", count);
		}
	}
}
