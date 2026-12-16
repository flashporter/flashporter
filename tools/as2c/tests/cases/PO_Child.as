package
{
	// a helper of T_PrivateNotOverride: a private f of its own, another member than PO_Base's public f
	public class PO_Child extends PO_Base
	{
		private function f():String { return "child"; }
	}
}
