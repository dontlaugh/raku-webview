// The JS half of the bridge: `await raku.<name>(...args)` calls the Raku sub of that name.
//
//   await raku.greet("Camelia")     -> sub greet($name)
//   await raku.wordCount(text)      -> sub word-count($text)   (camelCase maps to kebab-case)
//   await raku["word-count"](text)  -> same thing
//   await raku.$reload()            -> re-evaluates app/*.raku without restarting
//
// Arguments and results are plain JSON values: objects <-> hashes, arrays <-> lists.
window.raku = new Proxy(
    {},
    {
        get(_, name) {
            if (typeof name !== "string") {
                return undefined;
            }

            if (name === "$reload") {
                return () => saucer.exposed.raku_reload();
            }

            const sub = name.replace(/[A-Z]/g, c => "-" + c.toLowerCase());

            return async (...args) => {
                try {
                    return JSON.parse(await saucer.exposed.raku_call(sub, JSON.stringify(args)));
                } catch (error) {
                    throw new Error(`raku.${name}: ${error}`);
                }
            };
        },
    }
);
