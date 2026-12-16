package
{
	// a helper of T_PrivateNotOverride: a public method f
	public class PO_Base
	{
		public function f():String { return "base"; }
		public function g():String { return f(); }
	}
}
