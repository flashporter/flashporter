// flash.net.registerClassAlias: the alias is stored in SharedObject.aliases, but nothing reads it
// back: a saved typed object comes back as a plain Object (SharedObject.as).
// ADAPTATION: getClassByAlias and the alias restore of saved objects are not implemented.
package flash.net
{
	public function registerClassAlias(aliasName:String, classObject:Class):void
	{
		SharedObject.aliases[aliasName] = classObject;
	}
}
