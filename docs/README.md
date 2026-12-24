# The docs

For people who write clients for EngineWire, trust it with a project, or add to it. To set it up and use it, start with the [README](../README.md) or the [wiki](https://github.com/ChiR24/Unreal_mcp/wiki).

<!-- GitHub tints every second row; the empty rows keep the pictures on the untinted ones. -->
<table>
  <tr>
    <td width="50%" valign="top">
      <a href="gateway-client-guide.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/gateway-dark.avif">
        <img src="../Public/docs/gateway.webp" alt="The words ONE DOOR as a city wall with one red gate, and the whole catalog as towers behind it." width="100%">
      </picture></a>
      <h3><a href="gateway-client-guide.md">Gateway client guide</a></h3>
      <p>One tool, four operations: connecting, finding a capability, running it, every option and every error code.</p>
    </td>
    <td width="50%" valign="top">
      <a href="security-and-receipts.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/readme/eight-gates-dark.avif">
        <img src="../Public/readme/eight-gates.webp" alt="A walled road that spells yes, with eight gates on it." width="100%">
      </picture></a>
      <h3><a href="security-and-receipts.md">Security and receipts</a></h3>
      <p>Eight gates, scopes, consent, callers held to one folder, and a log that shows when somebody changed it.</p>
    </td>
  </tr>
  <tr></tr>
  <tr>
    <td width="50%" valign="top">
      <a href="remote-access.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/readme/remote-access-dark.avif">
        <img src="../Public/readme/remote-access.webp" alt="A wire from the word CLOUD through a tunnel to the word EDITOR, where door 3001 stands open." width="100%">
      </picture></a>
      <h3><a href="remote-access.md">Remote access</a></h3>
      <p>Let ChatGPT or claude.ai into your editor, step by step, and what such an app can never do.</p>
    </td>
    <td width="50%" valign="top">
      <a href="protocol.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/protocol-dark.avif">
        <img src="../Public/docs/protocol.webp" alt="CLIENT and EDITOR send each other messages across two streets." width="100%">
      </picture></a>
      <h3><a href="protocol.md">Protocol</a></h3>
      <p>MCP on the wire: versions, sessions, cancelling, and calls that become tasks.</p>
    </td>
  </tr>
  <tr></tr>
  <tr>
    <td width="50%" valign="top">
      <a href="mcp-primitives.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/primitives-dark.avif">
        <img src="../Public/docs/primitives.webp" alt="RESOURCES, PROMPTS, COMPLETIONS and PROGRESS, each in the state it names." width="100%">
      </picture></a>
      <h3><a href="mcp-primitives.md">MCP primitives</a></h3>
      <p>What there is besides tools: six resources, fifteen prompts, completions and progress.</p>
    </td>
    <td width="50%" valign="top">
      <a href="performance-and-evidence.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/evidence-dark.avif">
        <img src="../Public/docs/evidence.webp" alt="HELD stands, MEASURED ONCE has faded, NOT MEASURED is an outline." width="100%">
      </picture></a>
      <h3><a href="performance-and-evidence.md">Performance and evidence</a></h3>
      <p>What a test holds on every run, what was measured once, and what nobody has measured.</p>
    </td>
  </tr>
  <tr></tr>
  <tr>
    <td width="50%" valign="top">
      <a href="editor-plugin-extension.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/extending-dark.avif">
        <img src="../Public/docs/extending.webp" alt="A crane sets the last letter of ADD YOURS." width="100%">
      </picture></a>
      <h3><a href="editor-plugin-extension.md">Extending the plugin</a></h3>
      <p>Add an action, a bridge to an engine plugin, or capabilities from a plugin of your own.</p>
    </td>
    <td width="50%" valign="top">
      <a href="testing-guide.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/testing-dark.avif">
        <img src="../Public/docs/testing.webp" alt="A crowd spells ALL BUT ONE with umbrellas, and one red umbrella stands apart." width="100%">
      </picture></a>
      <h3><a href="testing-guide.md">Testing guide</a></h3>
      <p>What the unit tests and search checks cover, and how to test plugin behavior in Unreal.</p>
    </td>
  </tr>
  <tr></tr>
  <tr>
    <td width="50%" valign="top">
      <a href="Engine-API-Reference.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/engine-api-dark.avif">
        <img src="../Public/docs/engine-api.webp" alt="Unreal's headers as rows of books." width="100%">
      </picture></a>
      <h3><a href="Engine-API-Reference.md">Unreal API notes</a></h3>
      <p>UE 5.6-era API notes and illustrative snippets, grouped by subject.</p>
    </td>
    <td width="50%" valign="top">
      <a href="Roadmap.md"><picture>
        <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/roadmap-dark.avif">
        <img src="../Public/docs/roadmap.webp" alt="The numbers 1 to 48 as a town under construction." width="100%">
      </picture></a>
      <h3><a href="Roadmap.md">Roadmap</a></h3>
      <p>Forty-eight areas: what stands, what is half built, what is planned.</p>
    </td>
  </tr>
</table>

Two files here are generated from the capability records and never edited by hand:

- [Action reference](action-reference.generated.md): built-in capabilities, public action names, scopes and consent, including parameter-specific requirements.
- [Extension record schema](extension-records.schema.generated.json): the shape of the records [another plugin](editor-plugin-extension.md#capabilities-from-another-plugin) hands over.
