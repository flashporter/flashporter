package {
	// the same simple name as casepkg3.CaseSame, which it extends by its full name
	public class CaseSame extends casepkg3.CaseSame {
		override public function name():String {
			return "top+" + super.name();
		}
	}
}
