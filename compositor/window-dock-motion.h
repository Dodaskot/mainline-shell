/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WINDOW_DOCK_MOTION_H
#define MAINLINE_WINDOW_DOCK_MOTION_H

struct window_dock_part {
	struct wlr_scene_buffer *scene;
	struct wlr_box box;
};

struct window_dock_motion {
	struct wlr_box from, target, shown;
	double initial_velocity[4], velocity[4];
	int origin_x, origin_y;
	size_t count;
	struct window_dock_part parts[WINDOW_SNAPSHOT_MAX_BUFFERS];
};

static void window_dock_anchor_clear(struct mainline_toplevel *window) {
	if (!window->dock_anchor_surface) {
		return;
	}
	wl_list_remove(&window->dock_anchor_destroy.link);
	window->dock_anchor_surface=NULL;
}

static void window_dock_anchor_destroy(struct wl_listener *listener,void *data) {
	struct mainline_toplevel *window=wl_container_of(listener,window,dock_anchor_destroy);
	window_dock_anchor_clear(window);
}

static void window_dock_anchor_set(struct mainline_toplevel *window,struct wlr_surface *surface,struct wlr_box box) {
	if (window->dock_anchor_surface!=surface) {
		window_dock_anchor_clear(window);
		window->dock_anchor_surface=surface;
		window->dock_anchor_destroy.notify=window_dock_anchor_destroy;
		wl_signal_add(&surface->events.destroy,&window->dock_anchor_destroy);
	}
	window->dock_anchor=box;
}

static struct wlr_box window_dock_target(struct mainline_toplevel *window,struct wlr_box from) {
	struct wlr_surface *surface=window->dock_anchor_surface;
	struct wlr_box anchor=window->dock_anchor;
	struct wlr_layer_surface_v1 *layer=surface?wlr_layer_surface_v1_try_from_wlr_surface(surface):NULL;
	struct mainline_layer *native=layer?layer->data:NULL;
	int x,y;
	if (native&&surface->mapped&&layer->output==window->output->wlr_output&&
			anchor.x+anchor.width<=surface->current.width&&anchor.y+anchor.height<=surface->current.height&&
			wlr_scene_node_coords(&native->scene->tree->node,&x,&y)) {
		anchor.x+=x;
		anchor.y+=y;
	} else {
		struct wlr_box output;
		wlr_output_layout_get_box(window->server->output_layout,window->output->wlr_output,&output);
		anchor=(struct wlr_box){output.x+output.width/2-13,output.y+output.height-47,26,26};
	}
	double scale=fmin((double)anchor.width/from.width,(double)anchor.height/from.height);
	int width=(int)fmax(1,round(from.width*scale)),height=(int)fmax(1,round(from.height*scale));
	return (struct wlr_box){anchor.x+(anchor.width-width)/2,anchor.y+(anchor.height-height)/2,width,height};
}

static void window_dock_part(struct wlr_scene_buffer *buffer,int x,int y,void *data) {
	(void)x;(void)y;
	struct window_dock_motion *motion=data;
	if (!buffer->buffer||motion->count>=WINDOW_SNAPSHOT_MAX_BUFFERS) {
		return;
	}
	int width=buffer->dst_width,height=buffer->dst_height;
	if (!width||!height) {
		bool turned=(buffer->transform&1)!=0;
		width=turned?buffer->buffer->height:buffer->buffer->width;
		height=turned?buffer->buffer->width:buffer->buffer->height;
	}
	motion->parts[motion->count++]=(struct window_dock_part){buffer,{buffer->node.x,buffer->node.y,width,height}};
}

static void window_dock_motion_tick(struct window_transition *transition,double progress) {
	struct window_dock_motion *motion=transition->dock;
	struct wlr_box from=motion->from;
	struct wlr_box shown=window_motion_sample(from,motion->target,transition->duration,
		motion->initial_velocity,motion->velocity,progress);
	double scale_x=(double)shown.width/from.width,scale_y=(double)shown.height/from.height;
	for (size_t i=0;i<motion->count;i++) {
		struct window_dock_part *part=&motion->parts[i];
		struct wlr_box box=part->box;
		int x=(int)lround((motion->origin_x+box.x-from.x)*scale_x);
		int y=(int)lround((motion->origin_y+box.y-from.y)*scale_y);
		wlr_scene_node_set_position(&part->scene->node,shown.x-motion->origin_x+x,shown.y-motion->origin_y+y);
		wlr_scene_buffer_set_dest_size(part->scene,(int)fmax(1,round(box.width*scale_x)),
			(int)fmax(1,round(box.height*scale_y)));
	}
	motion->shown=shown;
}

static void window_animate_dock(struct mainline_toplevel *window,bool show) {
	unsigned duration=window_motion_duration(window);
	struct wlr_box from=window_geometry_shown(window);
	if (!duration||!window->output||from.width<=0||from.height<=0) {
		window_transition_finish(window->transition);
		return;
	}
	struct mainline_server *server=window->server;
	struct window_transition *previous=window->transition;
	float opacity=previous?previous->opacity:show?0.f:1.f;
	struct wlr_box target=window_dock_target(window,from);
	if (show) {
		double velocity[4]={0};
		if (previous&&previous->dock) {
			target=previous->dock->shown;
			memcpy(velocity,previous->dock->velocity,sizeof(velocity));
		}
		window_transition_finish(previous);
		window_geometry_begin(window,target,false);
		struct window_geometry_motion *geometry=window->geometry_motion;
		if (geometry) {
			memcpy(geometry->initial_velocity,velocity,sizeof(velocity));
			memcpy(geometry->velocity,velocity,sizeof(velocity));
		}
		if (wl_list_length(&server->transitions)<WINDOW_MOTION_MAX_JOBS) {
			window_transition_start(server,&window->transition,window->scene_tree,false,false,duration,opacity,1.f);
		}
		return;
	}
	window_transition_finish(previous);
	if (wl_list_length(&server->transitions)>=WINDOW_MOTION_MAX_JOBS) {
		return;
	}
	struct wlr_scene_tree *snapshot=window_visibility_snapshot(window);
	if (!snapshot) {
		return;
	}
	struct window_transition *transition=window_transition_start(server,&window->transition,snapshot,
		true,false,duration,opacity,0.f);
	if (!transition) {
		return;
	}
	wlr_scene_node_set_enabled(&snapshot->node,true);
	struct window_dock_motion *motion=calloc(1,sizeof(*motion));
	if (!motion) {
		return;
	}
	motion->from=motion->shown=from;
	motion->target=target;
	if (window->geometry_motion) {
		memcpy(motion->initial_velocity,window->geometry_motion->velocity,sizeof(motion->initial_velocity));
		memcpy(motion->velocity,motion->initial_velocity,sizeof(motion->velocity));
	}
	wlr_scene_node_coords(&snapshot->node,&motion->origin_x,&motion->origin_y);
	wlr_scene_node_for_each_buffer(&snapshot->node,window_dock_part,motion);
	transition->dock=motion;
}

#endif
