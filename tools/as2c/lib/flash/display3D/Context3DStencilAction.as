// flash.display3D.Context3DStencilAction written in AS3 (tools/as2c/lib): the stencil operations of
// setStencilActions. The C renderer numbers them in this order (stage3d.h AGAL_STENCIL_*).
package flash.display3D
{
	public final class Context3DStencilAction
	{
		public static const KEEP:String = "keep";
		public static const ZERO:String = "zero";
		public static const SET:String = "set";
		public static const INVERT:String = "invert";
		public static const INCREMENT_SATURATE:String = "incrementSaturate";
		public static const DECREMENT_SATURATE:String = "decrementSaturate";
		public static const INCREMENT_WRAP:String = "incrementWrap";
		public static const DECREMENT_WRAP:String = "decrementWrap";
	}
}
