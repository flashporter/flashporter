package casepkg2 {
	import casepkg1.caseBase;

	public class CaseBase extends caseBase {
		public var y:int = 2;
		override public function who():String {
			return "upper" + super.who() + y;
		}
	}
}
