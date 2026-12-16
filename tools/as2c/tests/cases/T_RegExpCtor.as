// The RegExp constructor as in Flash (Ruffle's regexp_constr test): new RegExp() has the source "" and
// matches the empty String; flags with a RegExp, even "", are a TypeError #1100
package
{
	public class T_RegExpCtor
	{
		public static function run():void
		{
			var r:RegExp = new RegExp();
			trace(r, r.source == "", r.source.length, r.test("abc"), "abc".replace(r, "-"));
			var u:* = undefined;
			trace(new RegExp(u, u), new RegExp(null, null), new RegExp("a", null).global);
			try {
				new RegExp(/a/s, "");
			} catch (e:TypeError) {
				trace("TypeError", e.errorID);
			}
			try {
				new RegExp(/a/, "g");
			} catch (e2:Error) {
				trace(e2 is TypeError, e2.message);
			}
			var copy:RegExp = new RegExp(/a+/gi);
			trace(copy, copy.global, new RegExp(/b/, u));
			trace(new RegExp("x+", "g"), new RegExp("c", "i").test("C"));
		}
	}
}
