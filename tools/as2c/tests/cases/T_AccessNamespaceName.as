// 2026-12-16: a name in an access namespace with no object before it (public::setStyle(...), as LevelUp's
// mx/styles/CSSStyleDeclaration.as:169 writes) stopped the parser: "unexpected 'public' in an expression".
// obj.public::name already worked. Found by reading the translator (no game showed it yet; audit
// CODE_REVIEW_TOOLS 2026-12-08, O2).
package {
	public class T_AccessNamespaceName {
		private var count:int = 1;

		public function setStyle(name:String, value:*):void {
			trace(name, value, private::count);
		}

		private function helper():int {
			return 7;
		}

		public static function run():void {
			var o:T_AccessNamespaceName = new T_AccessNamespaceName();
			o.go();
		}

		public function go():void {
			public::setStyle("a", 1);
			private::count = 2;
			this.public::setStyle("b", private::helper());
		}
	}
}
