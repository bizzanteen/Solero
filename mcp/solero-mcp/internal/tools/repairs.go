package tools

import (
	"context"
	"encoding/json"
	"fmt"

	"github.com/modelcontextprotocol/go-sdk/mcp"
	"github.com/solero/solero-mcp/internal/soleroclient"
)

type repairNexusModArgs struct {
	TargetModID string `json:"target_mod_id" jsonschema:"The local mod id from list_mods to repair in place"`
	NexusModID  string `json:"nexus_mod_id" jsonschema:"The numeric Nexus mod id from the mod's meta.ini"`
	FileID      string `json:"file_id" jsonschema:"The numeric Nexus file id from the mod's meta.ini"`
	Game        string `json:"game" jsonschema:"The Nexus game domain from the mod metadata (for example oblivionremastered or oblivion)"`
}

func RepairNexusMod(client *soleroclient.Client) func(context.Context, *mcp.CallToolRequest, repairNexusModArgs) (*mcp.CallToolResult, any, error) {
	return func(_ context.Context, _ *mcp.CallToolRequest, in repairNexusModArgs) (*mcp.CallToolResult, any, error) {
		resp, err := client.RepairNexusMod(in.TargetModID, in.NexusModID, in.FileID, in.Game)
		if err != nil {
			return toolErr(err.Error()), nil, nil
		}
		b, _ := json.MarshalIndent(resp, "", "  ")
		return &mcp.CallToolResult{
			Content: []mcp.Content{&mcp.TextContent{Text: fmt.Sprintf("Repair request queued:\n%s", string(b))}},
		}, nil, nil
	}
}

type repairStatusArgs struct {
	RequestID string `json:"request_id" jsonschema:"The request_id returned by repair_nexus_mod"`
}

func RepairStatus(client *soleroclient.Client) func(context.Context, *mcp.CallToolRequest, repairStatusArgs) (*mcp.CallToolResult, any, error) {
	return func(_ context.Context, _ *mcp.CallToolRequest, in repairStatusArgs) (*mcp.CallToolResult, any, error) {
		resp, err := client.RepairStatus(in.RequestID)
		if err != nil {
			return toolErr(err.Error()), nil, nil
		}
		b, _ := json.MarshalIndent(resp, "", "  ")
		return &mcp.CallToolResult{
			Content: []mcp.Content{&mcp.TextContent{Text: string(b)}},
		}, nil, nil
	}
}
