'use strict';

function notify(message) {
    if (window.wxHorizonMap) window.wxHorizonMap.postMessage(message);
}

let map;
let timeout;
function worldView() {
    map.fitBounds([[-180, -62], [180, 82]], {padding: 8, duration: 0});
}
window.worldView = worldView;

try {
    notify('map-status:local resources loaded');
    maplibregl.setWorkerUrl(new URL('maplibre-gl-csp-worker.js', location.href).href);
    map = new maplibregl.Map({
        container: 'map',
        style: 'https://tiles.openfreemap.org/styles/liberty',
        center: [0, 16],
        zoom: 1,
        maxZoom: 18,
        pitchWithRotate: false,
        dragRotate: false,
        attributionControl: {compact: false}
    });
    map.touchZoomRotate.disableRotation();
    map.addControl(new maplibregl.NavigationControl({showCompass: false}), 'top-right');
    let reported = false;
    map.on('error', event => {
        if (!reported) {
            reported = true;
            notify('map-status:' + String(event.error || 'Tile service unavailable'));
        }
    });

    timeout = setTimeout(() => notify('unavailable'), 18000);
    map.once('load', () => {
        clearTimeout(timeout);
        worldView();
        const empty = {type: 'FeatureCollection', features: []};
        map.addSource('horizon-grid', {type: 'geojson', data: empty});
        map.addLayer({id: 'horizon-grid', type: 'line', source: 'horizon-grid',
            paint: {'line-color': '#334f5d', 'line-opacity': 0.45, 'line-dasharray': [2, 3]}});
        map.addSource('horizon-route', {type: 'geojson', data: empty});
        map.addLayer({id: 'horizon-route-line', type: 'line', source: 'horizon-route',
            filter: ['==', ['geometry-type'], 'LineString'],
            paint: {'line-color': '#ffbb49', 'line-width': 4}});
        map.addLayer({id: 'horizon-route-ends', type: 'circle', source: 'horizon-route',
            filter: ['==', ['geometry-type'], 'Point'],
            paint: {'circle-color': ['case', ['get', 'home'], '#ffbb49', '#69e2d1'],
                'circle-radius': 6, 'circle-stroke-color': '#102a42', 'circle-stroke-width': 2}});
        map.addSource('horizon-spots', {type: 'geojson', data: empty});
        map.addLayer({id: 'horizon-spots', type: 'circle', source: 'horizon-spots',
            paint: {'circle-color': ['case', ['get', 'tx'], '#ff7a42', '#19c5ab'],
                'circle-radius': ['case', ['get', 'selected'], 8, 6],
                'circle-stroke-color': ['case', ['get', 'selected'], '#69e2d1', '#102a42'],
                'circle-stroke-width': ['case', ['get', 'selected'], 3, 1.5]}});
        // Render callsigns with local fonts. Basemap font requests and symbol
        // collisions with place names must not hide the station labels.
        const labelOverlay = document.createElement('div');
        labelOverlay.className = 'station-label-overlay';
        map.getContainer().appendChild(labelOverlay);
        const positionHint = document.createElement('div');
        positionHint.className = 'position-hint';
        positionHint.hidden = true;
        positionHint.textContent = 'Select a station with a locator. The route also needs your own locator.';
        map.getContainer().appendChild(positionHint);
        const hoverLabel = new maplibregl.Popup({
            closeButton: false, closeOnClick: false, className: 'station-hover', offset: 10
        });
        let labelEntries = [];
        let hovered = [];
        function renderLabels() {
            const width = labelOverlay.clientWidth;
            const height = labelOverlay.clientHeight;
            const occupied = [];
            const center = map.getCenter().lng;
            for (const {spot, label, width: labelWidth, height: labelHeight} of labelEntries) {
                const lon = spot.lon + Math.round((center - spot.lon) / 360) * 360;
                const point = map.project([lon, spot.lat]);
                const rightX = point.x + 9;
                const leftX = point.x - labelWidth - 9;
                const x = rightX + labelWidth <= width ? rightX : leftX;
                const y = Math.max(0, point.y - labelHeight);
                const overlaps = occupied.some(box => x < box.right && x + labelWidth > box.x &&
                    y < box.bottom && y + labelHeight > box.y);
                const visible = point.x >= 0 && point.x <= width && point.y >= 0 && point.y <= height &&
                    x >= 0 && (!overlaps || spot.selected);
                label.style.visibility = visible ? 'visible' : 'hidden';
                if (visible) {
                    label.style.transform = `translate(${Math.round(x)}px,${Math.round(y)}px)`;
                    occupied.push({x, y, right: x + labelWidth, bottom: y + labelHeight + 2});
                }
            }
        }
        map.on('move', renderLabels);
        map.on('resize', renderLabels);
        map.on('mousemove', 'horizon-spots', event => {
            map.getCanvas().style.cursor = 'pointer';
            const calls = [...new Set(event.features.map(feature => feature.properties.call))];
            if (calls.join(',') !== hovered.join(',')) {
                hovered = calls;
                hoverLabel.setText(calls.join(' · ')).setLngLat(event.lngLat).addTo(map);
            }
        });
        map.on('mouseleave', 'horizon-spots', () => {
            map.getCanvas().style.cursor = '';
            hovered = [];
            hoverLabel.remove();
        });
        map.on('click', 'horizon-spots', event => {
            const spots = [...new Map(event.features.map(feature =>
                [feature.properties.id, feature.properties])).values()];
            if (spots.length === 1) {
                notify('select:' + spots[0].revision + ':' + spots[0].id);
                return;
            }
            const list = document.createElement('div');
            const popup = new maplibregl.Popup().setLngLat(event.lngLat).setDOMContent(list).addTo(map);
            for (const spot of spots) {
                const button = document.createElement('button');
                button.textContent = spot.call;
                button.addEventListener('click', () => {
                    notify('select:' + spot.revision + ':' + spot.id);
                    popup.remove();
                });
                list.appendChild(button);
            }
        });
        const boundaries = map.getStyle().layers.filter(layer =>
            layer['source-layer'] === 'boundary').map(layer => layer.id);
        const gridLines = [];
        for (let lon = -180; lon < 180; lon += 30) gridLines.push([[lon, -85], [lon, 85]]);
        for (let lat = -60; lat <= 60; lat += 30) {
            for (let lon = -180; lon < 180; lon += 30) gridLines.push([[lon, lat], [lon + 30, lat]]);
        }
        const grid = {type: 'FeatureCollection', features: gridLines.map(coordinates =>
            ({type: 'Feature', properties: {}, geometry: {type: 'LineString', coordinates}}))};
        window.horizonUpdate = function(spots, gridVisible, borders, labels,
            route = [], origin = '', destination = '', recenter = false, region = null, view = 0) {
            const ends = region ? [
                {lon: region[0], lat: region[1], call: destination + '  ' + region[3], home: false, selected: true}
            ] : route.length >= 2 ? [
                {lon: route[0][0], lat: route[0][1], call: origin, home: true, selected: true},
                {lon: route.at(-1)[0], lat: route.at(-1)[1], call: destination, home: false, selected: true}
            ] : [];
            const routeFeatures = ends.map(end => ({type: 'Feature', properties: {home: end.home},
                geometry: {type: 'Point', coordinates: [end.lon, end.lat]}}));
            if (route.length >= 2)
                routeFeatures.unshift({type: 'Feature', properties: {},
                    geometry: {type: 'LineString', coordinates: route}});
            positionHint.hidden = view === 0 || ends.length > 0;
            positionHint.textContent = view === 2 ? 'Select a station with a locator.' :
                'Select a station with a locator. The route also needs your own locator.';
            map.getSource('horizon-route').setData({type: 'FeatureCollection', features: routeFeatures});
            map.getSource('horizon-spots').setData({type: 'FeatureCollection', features: spots.map(s => ({
                type: 'Feature', properties: s, geometry: {type: 'Point', coordinates: [s.lon, s.lat]}
            }))});
            map.getSource('horizon-grid').setData(gridVisible ? grid : empty);
            for (const layer of boundaries) map.setLayoutProperty(layer, 'visibility', borders ? 'visible' : 'none');
            const visible = spots.filter(spot => labels || spot.selected)
                .sort((a, b) => Number(b.selected) - Number(a.selected) ||
                    Number(b.tx) - Number(a.tx) || a.call.localeCompare(b.call));
            labelOverlay.replaceChildren();
            labelEntries = [...visible, ...ends].map(spot => {
                const label = document.createElement('span');
                label.className = 'station-label' + (spot.selected ? ' selected' : spot.tx ? ' tx' : '');
                label.textContent = spot.call;
                labelOverlay.appendChild(label);
                return {spot, label};
            });
            for (const entry of labelEntries) {
                entry.width = entry.label.offsetWidth;
                entry.height = entry.label.offsetHeight;
            }
            map.resize();
            if (recenter) {
                if (region) {
                    map.jumpTo({center: region.slice(0, 2), zoom: region[2]});
                } else if (route.length >= 2) {
                    const lon = route.map(point => point[0]);
                    const lat = route.map(point => point[1]);
                    map.fitBounds([[Math.min(...lon), Math.min(...lat)], [Math.max(...lon), Math.max(...lat)]],
                        {padding: 36, maxZoom: 9, duration: 0});
                } else {
                    worldView();
                }
            }
            renderLabels();
        };
        document.getElementById('loading').remove();
        notify('ready');
    });
} catch (error) {
    clearTimeout(timeout);
    notify('map-status:' + String(error));
    notify('unavailable');
}
