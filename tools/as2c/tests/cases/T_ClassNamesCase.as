package {
	import casepkg1.caseBase;
	import casepkg2.CaseBase;

	/** 2026-12-18, Big Pixel Racing: Box2D's b2ContactListener and the game's B2ContactListener (which extends it) are two
	 * classes whose names differ only in case; the C macro of their struct fields (B2CONTACTLISTENER_FIELDS) was one name
	 * for both and the generated header did not compile. */
	public class T_ClassNamesCase {
		public static function run():void {
			var a:caseBase = new caseBase();
			var b:CaseBase = new CaseBase();
			trace(a.who());
			trace(b.who());
			trace(b is caseBase, a is CaseBase);
		}
	}
}
