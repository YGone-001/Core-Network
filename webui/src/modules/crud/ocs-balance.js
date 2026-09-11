import {
  fetchCollection,
  fetchDocument,
  createDocument,
  updateDocument,
  deleteDocument
} from './actions'

export const MODEL = 'ocs_balances';
export const URL = '/OcsBalance';

export const fetchOcsBalances = (params = {}) => {
  return fetchCollection(MODEL, URL, params, { idProperty: 'imsi' });
}

export const fetchOcsBalance = (imsi, params = {}) => {
  return fetchDocument(MODEL, imsi, `${URL}/${imsi}`, params, { idProperty: 'imsi' });
}

export const createOcsBalance = (params = {}, data = {}) => {
  return createDocument(MODEL, URL, params, data, { idProperty: 'imsi' });
}

export const updateOcsBalance = (imsi, params = {}, data = {}) => {
  return updateDocument(MODEL, imsi, `${URL}/${imsi}`, params, data, { idProperty: 'imsi' });
}

export const deleteOcsBalance = (imsi, params = {}) => {
  return deleteDocument(MODEL, imsi, `${URL}/${imsi}`, params, { idProperty: 'imsi' });
}
