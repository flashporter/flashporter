// flash.net.registerClassAlias: the alias is stored in SharedObject.aliases; a saved object of that class
// is written with the alias and comes back as that class (SharedObject.as, T_SaveAlias).
// ADAPTATION: getClassByAlias is not implemented.
package flash.net
{
	public function registerClassAlias(aliasName:String, classObject:Class):void
	{
		SharedObject.aliases[aliasName] = classObject;
	}
}
