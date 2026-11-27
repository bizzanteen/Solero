package tools

import (
	"context"
	"encoding/json"

	"github.com/modelcontextprotocol/go-sdk/mcp"
	"github.com/solero/solero-mcp/internal/soleroclient"
)

type prepareArchiveArgs struct {
	ArchivePath string `json:"archive_path" jsonschema:"Absolute path to a local mod archive"`
	Name        string `json:"name,omitempty" jsonschema:"Optional display name for a new mod"`
	TargetModID string `json:"target_mod_id,omitempty" jsonschema:"Existing local mod id to update in place"`
}
type prepareNexusArgs struct {
	NexusModID  string `json:"nexus_mod_id" jsonschema:"Numeric Nexus mod id"`
	FileID      string `json:"file_id" jsonschema:"Numeric Nexus file id"`
	Game        string `json:"game" jsonschema:"Nexus game domain, for example skyrimspecialedition"`
	Name        string `json:"name,omitempty" jsonschema:"Optional display name for a new mod"`
	TargetModID string `json:"target_mod_id,omitempty" jsonschema:"Existing local mod id to update in place"`
}
type installSessionArgs struct {
	SessionID string            `json:"session_id" jsonschema:"Session id returned by prepare_mod_install"`
	Action    string            `json:"action" jsonschema:"get, choose, layout, commit, or cancel"`
	Choices   []map[string]any  `json:"choices,omitempty" jsonschema:"FOMOD option selections, each with id and selected"`
	Files     map[string]string `json:"files,omitempty" jsonschema:"For simple archives, reviewed mapping from archive paths to game-relative paths such as Data/meshes/example.nif"`
}

func installResult(resp map[string]any, err error) (*mcp.CallToolResult, any, error) {
	if err != nil {
		return toolErr(err.Error()), nil, nil
	}
	b, _ := json.MarshalIndent(resp, "", "  ")
	return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: string(b)}}}, nil, nil
}
func PrepareArchiveInstall(c *soleroclient.Client) func(context.Context, *mcp.CallToolRequest, prepareArchiveArgs) (*mcp.CallToolResult, any, error) {
	return func(_ context.Context, _ *mcp.CallToolRequest, a prepareArchiveArgs) (*mcp.CallToolResult, any, error) {
		return installResult(c.Install("prepare_install", map[string]any{"archivePath": a.ArchivePath, "name": a.Name, "targetModId": a.TargetModID}))
	}
}
func PrepareNexusInstall(c *soleroclient.Client) func(context.Context, *mcp.CallToolRequest, prepareNexusArgs) (*mcp.CallToolResult, any, error) {
	return func(_ context.Context, _ *mcp.CallToolRequest, a prepareNexusArgs) (*mcp.CallToolResult, any, error) {
		return installResult(c.Install("prepare_nexus_install", map[string]any{"nexusModId": a.NexusModID, "fileId": a.FileID, "game": a.Game, "name": a.Name, "targetModId": a.TargetModID}))
	}
}
func InstallSession(c *soleroclient.Client) func(context.Context, *mcp.CallToolRequest, installSessionArgs) (*mcp.CallToolResult, any, error) {
	return func(_ context.Context, _ *mcp.CallToolRequest, a installSessionArgs) (*mcp.CallToolResult, any, error) {
		action := map[string]string{"get": "get_install_session", "choose": "set_install_choices", "layout": "set_install_layout", "commit": "commit_install", "cancel": "cancel_install"}[a.Action]
		if action == "" {
			return toolErr("action must be get, choose, layout, commit, or cancel"), nil, nil
		}
		args := map[string]any{"sessionId": a.SessionID}
		if a.Action == "choose" {
			args["choices"] = a.Choices
		}
		if a.Action == "layout" {
			args["files"] = a.Files
		}
		return installResult(c.Install(action, args))
	}
}
