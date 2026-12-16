// 2026-12-16: a hand-written source whose comment or text names param1 (as this one does) was taken for
// FFDec's output, and `frame = flag = cond ? 0 : 2` was then read as FFDec means it (flag = cond), not as
// AS3 says (flag = Boolean(0)). Found by reading the translator (no game showed it yet; audit
// CODE_REVIEW_TOOLS_B 2026-12-08, model.py:176).
package {
	public class T_CommentParamName {
		public static function run():void {
			var note:String = "param1";
			var cond:Boolean = true;
			var flag:Boolean = true;
			var frame:int = 5;
			frame = flag = cond ? 0 : 2;
			trace(frame, flag, note);
			cond = false;
			frame = flag = cond ? 0 : 2;
			trace(frame, flag);
		}
	}
}
