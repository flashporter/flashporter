package {
	// parseFloat with avmplus's quirks (Ruffle's string_to_f64): the scaling by a power of ten is not correctly
	// rounded, the exponent wraps at 32 bits, "10e-" is NaN, and spaces may come between "." or an exponent
	// with no digits and "Infinity"
	public class T_ParseFloatQuirks {
		public static function run():void {
			trace(parseFloat("+100e-100") == 9.999999999999998e-99, parseFloat("1e-98") == 1e-98);
			trace(parseFloat("1e4294967297"), parseFloat("1e2147483648"), parseFloat("1e-2147483648"));
			trace(parseFloat("10e-"), parseFloat("10e"), parseFloat("10e-x"), parseFloat("e10"));
			trace(parseFloat("Infinitya"), parseFloat("Infinity   a"), parseFloat(".   Infinity"), parseFloat("e10   Infinity"),
				parseFloat("-.e10 Infinity"), parseFloat("1   Infinity"));
			trace(parseFloat("1.2345.678"), parseFloat("3.5e2px"), parseFloat("0x10"), parseFloat("  -7.25  "));
			trace(parseFloat("12345678901234567890") == 12345678901234567890, parseFloat("1.25e1"));
		}
	}
}
