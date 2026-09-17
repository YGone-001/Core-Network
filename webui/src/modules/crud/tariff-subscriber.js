import {
  fetchCollection,
  fetchDocument,
  createDocument,
  updateDocument,
  deleteDocument
} from './actions'

export const MODEL = 'ocs_subscribers';
export const URL = '/TariffSubscriber';

export const fetchTariffSubscribers = (params = {}) => {
  return fetchCollection(MODEL, URL, params, { idProperty: 'imsi' });
}

export const fetchTariffSubscriber = (imsi, params = {}) => {
  return fetchDocument(MODEL, imsi, `${URL}/${imsi}`, params, { idProperty: 'imsi' });
}

export const createTariffSubscriber = (params = {}, data = {}) => {
  return createDocument(MODEL, URL, params, data, { idProperty: 'imsi' });
}

export const updateTariffSubscriber = (imsi, params = {}, data = {}) => {
  return updateDocument(MODEL, imsi, `${URL}/${imsi}`, params, data, { idProperty: 'imsi' });
}

export const deleteTariffSubscriber = (imsi, params = {}) => {
  return deleteDocument(MODEL, imsi, `${URL}/${imsi}`, params, { idProperty: 'imsi' });
}
